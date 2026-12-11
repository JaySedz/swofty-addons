"""Build the helper-free Proton edition from the sibling Driver Display sources."""
import json
import re
import subprocess
from pathlib import Path
from tempfile import NamedTemporaryFile
from zipfile import ZipFile, ZIP_DEFLATED


ROOT = Path(__file__).resolve().parent
SHARED = ROOT.parent / "driver-display"
BUILD = ROOT / "build"


def prepare_native(options):
    # Compile the shared HUD with profile settings and constant popup defaults.
    # Keep the Windows edition's source and its build outputs untouched.
    source = (SHARED / "native/src/driver_display.cpp").read_text(encoding="utf-8")
    native = {option["id"] for option in options if option["binds"] == "native"}
    bound = set()

    def declaration(match):
        kind, name, default = match.groups()
        if name in native:
            bound.add(name)
            return f"SWOFTY_SETTING({kind}, {name}, {default});"
        if name.startswith("pop_") or name in {"pace_targets", "start_lights", "radio_tags", "undercut"}:
            return f"constexpr {kind} {name} = {default};"
        raise ValueError(f"Setting {name} needs a Linux edition binding")

    source = re.sub(r"^DD_SETTING\(([^,]+), (\w+), ([^)]+)\);", declaration, source, flags=re.M)
    source, headers = re.subn(r'^#include "page_config.hpp".*$', '#include <deque>', source, flags=re.M)
    source, polls = re.subn(r"^    dd_cfg::poll\(dt\);.*\n", "", source, flags=re.M)
    if bound != native or (headers, polls) != (1, 1):
        raise ValueError("The HUD settings interface differs from the Linux manifest")
    (BUILD / "driver_display.cpp").write_text(source, encoding="utf-8")
    subprocess.run(["cmd.exe", "/d", "/c", "build-native.bat"], cwd=ROOT, check=True)


def main():
    manifest = json.loads((ROOT / "swofty.json").read_text())
    BUILD.mkdir(exist_ok=True)
    prepare_native(manifest["options"])
    operations = json.loads((SHARED / "erp/driver_display.json").read_text())["ops"]
    assets = {"erp/driver_display.json", "LICENSE", "icon.png"}
    for op in operations:
        if "source" in op:
            assets.add(op["source"])
        assets.update(op.get("sources", []))
    out = ROOT / "dist" / (manifest["id"] + ".swoftyaddon")
    out.parent.mkdir(exist_ok=True)
    with NamedTemporaryFile(dir=out.parent, delete=False) as temp:
        pending = Path(temp.name)
    try:
        with ZipFile(pending, "w", ZIP_DEFLATED) as z:
            z.write(ROOT / "swofty.json", "swofty.json")
            z.write(ROOT / "README.md", "README.md")
            z.write(BUILD / "driver_display.dll", "native/driver_display.dll")
            for asset in sorted(assets):
                z.write(SHARED / asset, asset)
        pending.replace(out)
    finally:
        pending.unlink(missing_ok=True)
    print(out)


if __name__ == "__main__":
    main()
