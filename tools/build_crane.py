#!/usr/bin/env python3
"""Build the DLTBRuntimeCrane.asi that has the binding for this module, for the offline simulation.

    python tools/build_crane.py                  # fetches the fork at the pinned commit
    python tools/build_crane.py --source DIR     # uses a checkout of it

DLTBRuntimeCrane is the Lua script host (GPL-3.0-only, by GhoulMonkey). The binding lives in the fork
https://github.com/Aeryle/DLTBRuntime-Crane, in asi/CraneOverlay.inc, and that repository builds and releases it.
This builds the same source with MSVC so that `tools/build.py --sim` has a host to run. Nothing of it is part of a
release of this repository.
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build  # noqa: E402  (the MSVC plumbing is shared)

ROOT = build.ROOT
BUILD = build.BUILD
FORK = "https://github.com/Aeryle/DLTBRuntime-Crane"
COMMIT = "bd38e5a0338c3d861453d7ee582b01b66dbac417"
# what the fork's build-asi.sh leaves out of the vendored Lua
LUA_EXCLUDED = {"lua.c", "luac.c", "lcorolib.c", "ldblib.c", "liolib.c", "linit.c", "loadlib.c", "loslib.c"}
OUTPUT = "DLTBRuntimeCrane.asi"


def run(arguments: list[str], cwd: Path | None = None) -> None:
    done = subprocess.run(arguments, cwd=cwd, capture_output=True, text=True, errors="replace")
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
        raise SystemExit(f"failed: {' '.join(arguments)}")


def fetch(target: Path) -> Path:
    if not (target / ".git").exists():
        run(["git", "clone", "--quiet", FORK, str(target)])
    run(["git", "fetch", "--quiet", "origin"], cwd=target)
    run(["git", "checkout", "--quiet", "--detach", COMMIT], cwd=target)
    return target


def unix(path: Path) -> bytes:
    return path.read_bytes().replace(b"\r\n", b"\n")


def prepare(source: Path) -> Path:
    header = source / "asi" / "include" / "DLTBOverlayAPI.h"
    if not header.exists():
        raise SystemExit(f"{source} is not a checkout of {FORK} (no asi/include/DLTBOverlayAPI.h)")
    if unix(header) != unix(ROOT / "include" / "DLTBOverlayAPI.h"):
        raise SystemExit("the fork's copy of DLTBOverlayAPI.h is not the one in include/: update it there first")
    work = BUILD / "crane"
    if work.exists():
        shutil.rmtree(work)
    shutil.copytree(source / "asi", work, ignore=shutil.ignore_patterns("build", "*.asi", "*.exe", "*.obj"))
    return work


def compile_asi(asi: Path) -> Path:
    lua = sorted(p.name for p in (asi / "vendor" / "src").glob("*.c") if p.name not in LUA_EXCLUDED)
    (asi / "obj").mkdir(exist_ok=True)
    command = ("cl /nologo /std:c11 /W3 /utf-8 /MT /O2 /GS /guard:cf /D_CRT_SECURE_NO_WARNINGS /I include /I vendor\\src /Foobj\\ "
               "Crane.c " + " ".join("vendor\\src\\" + name for name in lua) +
               f" /link /DLL /OUT:{OUTPUT} /IMPLIB:obj\\crane.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT /GUARD:CF kernel32.lib")
    script = asi / "build-msvc.cmd"
    script.write_text("@echo off\r\n"
                      f'call "{build.find_vcvars()}" >nul\r\n'
                      "if errorlevel 1 exit /b 1\r\n"
                      'pushd "%~dp0"\r\n'
                      f"{command}\r\n"
                      "set RESULT=%ERRORLEVEL%\r\n"
                      "popd\r\n"
                      "exit /b %RESULT%\r\n", newline="")
    done = subprocess.run(["cmd.exe", "/c", build.windows_path(script)], capture_output=True, text=True, errors="replace",
                          cwd="/mnt/c" if build.in_wsl() else None)
    noise = set(lua) | {"Crane.c", "Generating Code...", "Compiling..."}
    sys.stdout.write("\n".join(line for line in done.stdout.splitlines() if line.strip() not in noise) + "\n")
    sys.stderr.write(done.stderr)
    if done.returncode != 0:
        raise SystemExit(f"build failed ({done.returncode})")
    output = BUILD / OUTPUT
    shutil.copy(asi / OUTPUT, output)
    return output


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--source", type=Path, help="a checkout of the fork (default: clone it into build/crane-src)")
    arguments = parser.parse_args()
    print("built", compile_asi(prepare(arguments.source or fetch(BUILD / "crane-src"))))


if __name__ == "__main__":
    main()
