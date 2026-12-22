"""Check that reinstalling InkCanvas keeps the desktop entries and rescue launcher intact."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class LauncherTest(unittest.TestCase):
    def test_device_paths_and_redeployment(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            view = root / "system/config/desktop/view.json"
            view.parent.mkdir(parents=True)
            original = {
                "version": "8",
                "applications": {"U_Other": {"title": "Other"}},
                "view": {"groups": [{"title": "@General", "apps": ["U_Other"]}]},
            }
            view.write_text(json.dumps(original))
            for _ in range(2):
                subprocess.run([ROOT / "scripts/deploy_pb1030.sh", root], check=True)
            config = json.loads(view.read_bytes())
            entry = config["applications"].pop("U_InkCanvas")
            config["view"]["groups"][0]["apps"].remove("U_InkCanvas")
            self.assertEqual(config, original)
            self.assertEqual(json.loads(view.with_name("view.json.before-inkcanvas").read_bytes()), original)
            for field in ("path", "icon", "focused_icon"):
                item = Path(entry[field]).relative_to("/mnt/ext1")
                source = ROOT / ("build" if field == "path" else "assets") / item.name
                self.assertEqual((root / item).read_bytes(), source.read_bytes())
            self.assertEqual((root / "applications/InkCanvas Rescue.app").read_bytes(),
                             (root / "applications/InkCanvas.app").read_bytes())


if __name__ == "__main__":
    unittest.main()
