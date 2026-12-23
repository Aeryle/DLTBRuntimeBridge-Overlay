#!/usr/bin/env python3
"""Pack the built module for a release.

    python tools/build.py && python tools/make_release.py

Writes dist/:

    DLTBRuntimeBridge-Overlay-v<version>.zip   the module, its default settings, its licence, its scripts and the editor
                                               annotations, laid out from the game folder down
    overlay.json                               what this release is and what it needs (below)
    SHA256SUMS.txt

overlay.json is what CraneLoader and DLTBRuntimeBridge Restored decide by. "requires" lists, per file of the game's
binary folder, the exports this release calls. A Bridge or a game build that lacks one of them is not compatible with
it. The same file travels inside the archive as DLTBRuntimeBridge-Overlay.json, without the "archive" entry.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NAME = "DLTBRuntimeBridge-Overlay"
BIN = "ph_ft/work/bin/x64/"
FIXED_TIME = (2026, 1, 1, 0, 0, 0)
DLLS = {"X": "engine_x64_rwdi.dll", "XCORE": "engine_core_x64_rwdi.dll"}


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def version() -> str:
    header = (ROOT / "src" / "x_version.h").read_text()
    text = re.search(r'#define XO_VERSION "([^"]+)"', header).group(1)
    numbers = ".".join(re.search(rf"#define XO_VERSION_{part} (\d+)", header).group(1) for part in ("MAJOR", "MINOR", "PATCH"))
    if text != numbers:
        raise SystemExit(f"src/x_version.h disagrees with itself: {text} and {numbers}")
    return text


def requires() -> dict[str, list[str]]:
    needed: dict[str, list[str]] = {"DLTBRuntimeBridge.asi": ["DLTBBridgeGetAPI3"]}
    for line in (ROOT / "src" / "x_bindings.def").read_text().splitlines():
        found = re.match(r'(X|XCORE)\(\w+, \w+, "([^"]+)"\)', line)
        if found:
            needed.setdefault(DLLS[found.group(1)], []).append(found.group(2))
        elif re.match(r"X(CORE)?\(", line) and "X(group" not in line:
            raise SystemExit(f"cannot read this line of x_bindings.def: {line}")
    return {name: sorted(exports) for name, exports in needed.items()}


def as_json(value: dict) -> bytes:
    return (json.dumps(value, indent=1) + "\n").encode()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    parser.add_argument("--tag", help="refuse to pack unless this is the tag of the version in src/x_version.h")
    arguments = parser.parse_args()
    number = version()
    if arguments.tag and arguments.tag != f"v{number}":
        raise SystemExit(f"tag {arguments.tag} is not the version in src/x_version.h ({number})")
    module = ROOT / "build" / f"{NAME}.asi"
    if not module.exists():
        raise SystemExit("not built yet: run tools/build.py")
    if number.encode() not in module.read_bytes():
        raise SystemExit(f"{module} is not a build of version {number}: run tools/build.py")
    scripts = sorted((ROOT / "scripts").glob("*.lua"))
    manifest = {
        "format": 1,
        "name": NAME,
        "version": number,
        "module": {"file": f"{NAME}.asi", "sha256": sha256(module.read_bytes())},
        "scripts": [{"file": path.name, "sha256": sha256(path.read_bytes())} for path in scripts],
        "requires": requires(),
    }
    files = {
        BIN + f"{NAME}.asi": module.read_bytes(),
        BIN + f"{NAME}.ini": (ROOT / f"{NAME}.ini").read_bytes(),
        BIN + f"{NAME}.json": as_json(manifest),
        BIN + f"LICENSE-{NAME}.txt": (ROOT / "LICENSE").read_bytes(),
        "ph_ft/sdk/library/overlay.lua": (ROOT / "sdk" / "overlay.lua").read_bytes(),
    }
    files.update({BIN + "scripts/" + path.name: path.read_bytes() for path in scripts})
    arguments.out.mkdir(parents=True, exist_ok=True)
    archive = arguments.out / f"{NAME}-v{number}.zip"
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as out:
        for name in sorted(files):
            entry = zipfile.ZipInfo(name, FIXED_TIME)
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o644 << 16
            out.writestr(entry, files[name])
    manifest["archive"] = {"file": archive.name, "sha256": sha256(archive.read_bytes())}
    (arguments.out / "overlay.json").write_bytes(as_json(manifest))
    sums = "".join(f"{sha256((arguments.out / name).read_bytes())}  {name}\n" for name in (archive.name, "overlay.json"))
    (arguments.out / "SHA256SUMS.txt").write_bytes(sums.encode())
    print(archive)
    print(sums, end="")


if __name__ == "__main__":
    main()
