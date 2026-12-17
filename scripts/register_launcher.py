"""Add InkCanvas to the PocketBook home screen without touching other entries."""
import json
import os
from pathlib import Path
import shutil
import sys


def register(root: Path):
    view = root / "system/config/desktop/view.json"
    original = view.read_bytes()
    config = json.loads(original)
    apps = config["applications"]
    groups = config["view"]["groups"]
    key = "U_InkCanvas"
    mount = Path("/mnt/ext1")
    launcher = "applications/InkCanvas.app"
    # Relative paths didn't start the shell launcher. Use its absolute path on the reader.
    entry = {
        "path": str(mount / launcher),
        "title": "InkCanvas",
        "icon": str(mount / "applications/icons/desktop_app_inkcanvas.bmp"),
        "focused_icon": str(mount / "applications/icons/desktop_app_inkcanvas_f.bmp"),
    }
    for field in ("path", "icon", "focused_icon"):
        item = Path(entry[field]).relative_to(mount)
        if not (root / item).is_file():
            raise FileNotFoundError(item)
    if key in apps and apps[key].get("path") not in (launcher, entry["path"]):
        raise ValueError(f"{key} already points to another app")
    apps.setdefault(key, {}).update(entry)
    if not any(key in group.get("apps", []) for group in groups):
        general = next(group for group in groups if group["title"] == "@General")
        general.setdefault("apps", []).append(key)
    if json.loads(original) != config:
        backup = view.with_name("view.json.before-inkcanvas")
        if not backup.exists():
            shutil.copyfile(view, backup)
        staged = view.with_suffix(".inkcanvas.tmp")
        staged.write_text(json.dumps(config, ensure_ascii=False, indent=4) + "\n", encoding="utf-8")
        if view.read_bytes() != original:
            raise RuntimeError("The home-screen configuration changed during install; it was not overwritten")
        os.replace(staged, view)
    if json.loads(view.read_bytes()) != config:
        raise IOError("Could not verify the InkCanvas home-screen entry")
    print(f"Verified the PocketBook home-screen entry ({key})")


if __name__ == "__main__":
    register(Path(sys.argv[1]))
