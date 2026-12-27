#!/usr/bin/env python3
"""Build DLTBRuntimeBridge-Overlay.asi with MSVC.

    python tools/build.py            # build/DLTBRuntimeBridge-Overlay.asi
    python tools/build.py --test     # also build and run the native tests

Runs on Windows directly and from WSL (through cmd.exe). The compiler is found
with vswhere, or through the VCVARS64 environment variable (a path to
vcvars64.bat). Nothing but the Visual Studio C toolchain and the Windows SDK is
needed; the module links the static CRT and depends on kernel32 and user32.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
SOURCES = ["x_main.c", "x_script.c", "x_overlay.c", "x_map.c", "x_fit.c", "x_gui.c", "x_rtti.c", "x_engine.c",
           "x_log.c", "x_scene.c", "x_store.c", "x_value.c", "x_world.c", "x_zone.c"]
PURE = ["x_value.c", "x_scene.c", "x_store.c", "x_fit.c"]
OUTPUT = "DLTBRuntimeBridge-Overlay.asi"


def in_wsl() -> bool:
    return sys.platform.startswith("linux") and "microsoft" in os.uname().release.lower()


def windows_path(path: Path) -> str:
    if in_wsl():
        return subprocess.run(["wslpath", "-w", str(path)], check=True, capture_output=True, text=True).stdout.strip()
    return str(path)


def run_windows(arguments: list[str]) -> subprocess.CompletedProcess:
    return subprocess.run(arguments, capture_output=True, text=True, errors="replace")


def find_vcvars() -> str:
    explicit = os.environ.get("VCVARS64")
    if explicit:
        return explicit
    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    probe = "/mnt/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe" if in_wsl() else vswhere
    if not Path(probe).exists():
        raise SystemExit("vswhere.exe not found: install Visual Studio (C++ build tools) or set VCVARS64 to vcvars64.bat")
    found = run_windows([probe, "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                         "-property", "installationPath"]).stdout.strip().splitlines()
    if not found:
        raise SystemExit("no Visual Studio installation with the x64 C++ tools was found")
    return found[0].strip() + r"\VC\Auxiliary\Build\vcvars64.bat"


def embed_prelude(gen: Path) -> None:
    """The Lua library ships inside the module, as a byte array (a string literal that long does not compile)."""
    data = (ROOT / "lua" / "prelude.lua").read_bytes().replace(b"\r\n", b"\n")
    rows = [", ".join(str(b) for b in data[i:i + 24]) for i in range(0, len(data), 24)]
    text = ("/* Generated from lua/prelude.lua by tools/build.py. Do not edit. */\n"
            "static const unsigned char x_prelude_lua[] = {\n    " + ",\n    ".join(rows) + ",\n    0\n};\n")
    target = gen / "x_prelude.inc"
    if not target.exists() or target.read_text() != text:
        target.write_text(text)


def build(debug: bool) -> Path:
    gen = BUILD / "gen"
    obj = BUILD / "obj"
    gen.mkdir(parents=True, exist_ok=True)
    obj.mkdir(parents=True, exist_ok=True)
    embed_prelude(gen)
    flags = ["/nologo", "/std:c11", "/W4", "/WX", "/wd4201", "/wd4204", "/wd4221", "/utf-8", "/MT", "/GS", "/guard:cf", "/Zi",
             "/Od" if debug else "/O2", "/wd4324", "/D_CRT_SECURE_NO_WARNINGS", "/I", "build\\gen", "/Fo" + "build\\obj\\",
             "/Fd" + "build\\obj\\vc.pdb"]
    link = ["/link", "/DLL", "/OUT:build\\" + OUTPUT, "/PDB:build\\DLTBRuntimeBridge-Overlay.pdb", "/IMPLIB:build\\obj\\overlay.lib", "/INCREMENTAL:NO",
            "/OPT:REF", "/OPT:ICF", "/DYNAMICBASE", "/NXCOMPAT", "/GUARD:CF", "/DEBUG", "kernel32.lib", "user32.lib"]
    command = "cl " + " ".join(flags) + " " + " ".join("src\\" + s for s in SOURCES) + " build\\obj\\overlay.res " + " ".join(link)
    script = BUILD / "build.cmd"
    script.write_text("@echo off\r\n"
                      f'call "{find_vcvars()}" >nul\r\n'
                      "if errorlevel 1 exit /b 1\r\n"
                      'pushd "%~dp0.."\r\n'
                      "rc /nologo /fo build\\obj\\overlay.res src\\overlay.rc\r\n"
                      "if errorlevel 1 (popd & exit /b 2)\r\n"
                      f"{command}\r\n"
                      "set RESULT=%ERRORLEVEL%\r\n"
                      "popd\r\n"
                      "exit /b %RESULT%\r\n", newline="")
    shell = "cmd.exe" if in_wsl() or os.name == "nt" else None
    if shell is None:
        raise SystemExit("building the module needs Windows or WSL with Visual Studio installed")
    done = subprocess.run([shell, "/c", windows_path(script)], capture_output=True, text=True, errors="replace", cwd="/mnt/c" if in_wsl() else None)
    sys.stdout.write(done.stdout)
    sys.stderr.write(done.stderr)
    if done.returncode != 0:
        raise SystemExit(f"build failed ({done.returncode})")
    return BUILD / OUTPUT


HARNESS = ["x_engine.c", "x_gui.c", "x_rtti.c", "x_overlay.c", "x_map.c", "x_fit.c", "x_log.c", "x_scene.c", "x_value.c", "x_world.c",
           "x_zone.c"]


def harness(game_bin: str) -> int:
    """Build and run the offline check against the engine DLLs in game_bin (see tests/harness.c)."""
    obj = BUILD / "harness"
    obj.mkdir(parents=True, exist_ok=True)
    command = ("cl /nologo /std:c11 /W4 /WX /wd4201 /wd4204 /wd4221 /wd4324 /utf-8 /MT /O1 /D_CRT_SECURE_NO_WARNINGS "
               "/Fobuild\\harness\\ /Febuild\\harness\\harness.exe tests\\harness.c " + " ".join("src\\" + s for s in HARNESS) +
               " /link /INCREMENTAL:NO kernel32.lib user32.lib")
    script = BUILD / "harness.cmd"
    script.write_text("@echo off\r\n"
                      f'call "{find_vcvars()}" >nul\r\n'
                      "if errorlevel 1 exit /b 1\r\n"
                      'pushd "%~dp0.."\r\n'
                      f"{command} >build\\harness\\build.log 2>&1\r\n"
                      "if errorlevel 1 (type build\\harness\\build.log & popd & exit /b 3)\r\n"
                      'build\\harness\\harness.exe "%~1"\r\n'
                      "set RESULT=%ERRORLEVEL%\r\n"
                      "popd\r\n"
                      "exit /b %RESULT%\r\n", newline="")
    target = windows_path(Path(game_bin)) if in_wsl() and game_bin.startswith("/") else game_bin
    done = subprocess.run(["cmd.exe", "/c", windows_path(script), target], capture_output=True, text=True, errors="replace",
                          cwd="/mnt/c" if in_wsl() else None)
    sys.stdout.write(done.stdout)
    sys.stderr.write(done.stderr)
    return done.returncode


def simulate(game_bin: str, script_under_test: Path | None = None) -> int:
    """Run the built modules against a mock Bridge and a scripted Lua test (see tests/sim), then the
    shipped example, then script_under_test if there is one."""
    sim = BUILD / "sim"
    if sim.exists():
        shutil.rmtree(sim)
    (sim / "scripts").mkdir(parents=True)
    (sim / "obj").mkdir()
    for name in (OUTPUT, "DLTBRuntimeCrane.asi"):
        if not (BUILD / name).exists():
            raise SystemExit(f"{name} is not built yet (tools/build.py, tools/build_crane.py)")
        shutil.copy(BUILD / name, sim / name)
    shutil.copy(ROOT / "tests" / "sim" / "startup.lua", sim / "scripts" / "startup.lua")
    common = "/nologo /std:c11 /W4 /WX /wd4201 /wd4204 /wd4221 /wd4324 /utf-8 /MT /O1 /D_CRT_SECURE_NO_WARNINGS /Fobuild\\sim\\obj\\"
    script = BUILD / "sim.cmd"
    script.write_text("@echo off\r\n"
                      f'call "{find_vcvars()}" >nul\r\n'
                      "if errorlevel 1 exit /b 1\r\n"
                      'pushd "%~dp0.."\r\n'
                      f"cl {common} /LD tests\\sim\\mock_bridge.c /link /DLL /OUT:build\\sim\\DLTBRuntimeBridge.asi /IMPLIB:build\\sim\\obj\\mock.lib "
                      "/INCREMENTAL:NO kernel32.lib >build\\sim\\obj\\build.log 2>&1\r\n"
                      "if errorlevel 1 (type build\\sim\\obj\\build.log & popd & exit /b 3)\r\n"
                      f"cl {common} /Febuild\\sim\\sim.exe tests\\sim\\sim_host.c /link /INCREMENTAL:NO kernel32.lib >build\\sim\\obj\\build.log 2>&1\r\n"
                      "if errorlevel 1 (type build\\sim\\obj\\build.log & popd & exit /b 3)\r\n"
                      'build\\sim\\sim.exe "%~1" "%CD%\\build\\sim" %~2\r\n'
                      "set RESULT=%ERRORLEVEL%\r\n"
                      "popd\r\n"
                      "exit /b %RESULT%\r\n", newline="")
    target = windows_path(Path(game_bin)) if in_wsl() and game_bin.startswith("/") else game_bin
    done = subprocess.run(["cmd.exe", "/c", windows_path(script), target], capture_output=True, text=True, errors="replace",
                          cwd="/mnt/c" if in_wsl() else None)
    sys.stdout.write(done.stdout)
    sys.stderr.write(done.stderr)
    log = sim / "DLTBRuntimeBridge-Overlay.log"
    if log.exists():
        print("---- DLTBRuntimeBridge-Overlay.log ----")
        print(log.read_text(errors="replace"))
    if done.returncode != 0:
        return done.returncode

    # Then a real script, against the mock's fake world (three containers, one of which gets looted while a
    # script watches, and one collectable). No map or stash is open in a simulation, so this covers its
    # start-up and its closed-screen paths.
    def example(path: Path) -> str | None:
        print(f"---- script: {path.name} ----")
        shutil.copy(path, sim / "scripts" / "startup.lua")
        ran = subprocess.run(["cmd.exe", "/c", windows_path(script), target, "example"], capture_output=True, text=True, errors="replace",
                             cwd="/mnt/c" if in_wsl() else None)
        shown = [line for line in ran.stdout.splitlines() if "lua:" in line or "[sim]" in line or "ERROR" in line or "WARN" in line]
        print("\n".join(shown))
        return ran.stdout if ran.returncode == 0 else None

    output = example(ROOT / "scripts" / "overlay_first_run.lua")
    if output is None:
        return 1
    if "first_run: version" not in output or "world: 3 container(s)" not in output:
        print("overlay_first_run.lua did not report what it should have")
        return 1

    if script_under_test:
        stores = sim / "DLTBRuntimeBridge-Overlay"
        for old in stores.glob("*.store"):
            old.unlink()
        if example(script_under_test) is None:
            return 1
        for saved in sorted(stores.glob("*.store")):
            print(f"---- it stored {saved.name} ----")
            print(saved.read_text(errors="replace"))
    return 0


def native_tests() -> None:
    """The modules that need no game, with the platform's own C compiler."""
    out = BUILD / "tests"
    out.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which("gcc") or shutil.which("clang") or shutil.which("cc")
    if not compiler:
        print("native tests skipped: no gcc/clang on PATH")
        return
    binary = out / "test_pure"
    command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Wshadow", "-Wconversion", "-Wno-sign-conversion", "-g", "-O1",
               "-fsanitize=address,undefined", "-o", str(binary), str(ROOT / "tests" / "test_pure.c")] + [str(ROOT / "src" / s) for s in PURE] + ["-lm"]
    subprocess.run(command, check=True)
    subprocess.run([str(binary), str(out)], check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--debug", action="store_true", help="no optimisation")
    parser.add_argument("--test", action="store_true", help="also build and run the native tests")
    parser.add_argument("--test-only", action="store_true", help="only build and run the native tests")
    parser.add_argument("--harness", metavar="GAME_BIN_DIR",
                        help="only run the offline check against the engine DLLs in this directory (<game>/ph_ft/work/bin/x64)")
    parser.add_argument("--sim", metavar="GAME_BIN_DIR",
                        help="only run the offline simulation: the built modules, a mock Bridge and a Lua test, with no game")
    parser.add_argument("--script", metavar="FILE", type=Path,
                        help="with --sim: also run this Lua script in the simulation, and show what it stored")
    arguments = parser.parse_args()
    if arguments.script and not arguments.sim:
        parser.error("--script needs --sim")
    if arguments.script and not arguments.script.is_file():
        parser.error(f"{arguments.script} does not exist")
    if arguments.harness:
        raise SystemExit(harness(arguments.harness))
    if arguments.sim:
        raise SystemExit(simulate(arguments.sim, arguments.script))
    if arguments.test or arguments.test_only:
        native_tests()
    if not arguments.test_only:
        print("built", build(arguments.debug))


if __name__ == "__main__":
    main()
