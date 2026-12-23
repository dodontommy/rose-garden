"""Builds Rose Garden for the Mac, packs its release, and runs its self-test there. Run on a Mac (not on Windows).

    python3 packaging/macos/build.py [--offscreen] [--selftest OUT [--roms DIR]]

Configures and builds into build/macos/ with Apple Clang (Xcode or its command line tools; CMake on the PATH): one
universal program, arm64 and x86_64, for macOS 13 and newer (CMAKE_OSX_ARCHITECTURES, CMAKE_OSX_DEPLOYMENT_TARGET).
The build itself makes RoseGarden.app (Info.plist, the icon, the program's files in Contents/Resources) and, its
target rosegarden-zip, the release in build/macos/package/ (packaging/make_release.cmake -DSYSTEM=macos):
RoseGarden-<version>-macos-arm64.zip and RoseGarden-<version>-macos-x64.zip, each app thinned to its architecture
and signed ad hoc, each zip with its .sha256. This prints each zip's size and sum and keeps what macOS's tools say
of each app (lipo -archs, otool -L, codesign -dv) in build/macos/package-apps.txt.

With --selftest OUT and no --roms, the self-test's steps that need no ROM set (packaging/selftest_noroms.py, as the
CI workflow runs them): the start that asks for a set, and the group `release`, which checks both zips and starts
each app it can (the Intel one on Apple Silicon through Rosetta 2). With --roms DIR (the folder holding ibara.zip,
and ibarablk.zip and pinkswts.zip beside it), the whole self-test in one process, every group one after another.
--offscreen: no display (SDL's offscreen video and its software renderer), as the CI workflow runs it.
Exits non-zero when the build or a step fails.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path

TREE = Path(__file__).resolve().parents[2]
BUILD = TREE / "build" / "macos"
APP = BUILD / "RoseGarden.app"
PROGRAM = APP / "Contents" / "MacOS" / "RoseGarden"


def run(*args: str, env: dict | None = None) -> int:
    print("$ " + " ".join(args), flush=True)
    return subprocess.run(args, cwd=TREE, env=env).returncode


def said(*args: str) -> str:
    r = subprocess.run(args, capture_output=True, text=True)
    return (r.stdout + r.stderr).strip()


def version() -> str:
    return (TREE / "app" / "VERSION").read_text(encoding="utf-8").split()[0]


def build() -> bool:
    if run("cmake", "-S", str(TREE), "-B", str(BUILD), "-DCMAKE_BUILD_TYPE=Release",
           "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64", "-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0") != 0:
        return False
    return run("cmake", "--build", str(BUILD), "-j", str(os.cpu_count() or 2)) == 0


def report() -> bool:
    """Each zip's size and sum; what macOS's tools say of the app in each (unpacked by ditto, as a Mac unpacks it)."""
    lines: list[str] = []
    ok = True
    for word in ("arm64", "x64"):
        z = BUILD / "package" / f"RoseGarden-{version()}-macos-{word}.zip"
        if not z.is_file():
            print(f"FAIL  {z.name} was not made")
            ok = False
            continue
        sha = hashlib.sha256(z.read_bytes()).hexdigest()
        lines.append(f"{z.name}  {z.stat().st_size} bytes  sha256 {sha}")
        lines.append(f"  {z.name}.sha256: {(z.parent / (z.name + '.sha256')).read_bytes()!r}")
        unpacked = BUILD / "package-check" / word
        subprocess.run(["rm", "-rf", str(unpacked)])
        unpacked.mkdir(parents=True)
        subprocess.run(["ditto", "-x", "-k", str(z), str(unpacked)])
        app = unpacked / "RoseGarden.app"
        exe = app / "Contents" / "MacOS" / "RoseGarden"
        lines.append(f"  lipo -archs: {said('lipo', '-archs', str(exe))}")
        lines.append("  " + said("otool", "-L", str(exe)).replace("\n", "\n  "))
        lines.append("  " + said("codesign", "-dv", str(app)).replace("\n", "\n  "))
        lines.append("  " + said("codesign", "--verify", "--strict", "--verbose=2", str(app)).replace("\n", "\n  "))
    text = "\n".join(lines) + "\n"
    (BUILD / "package-apps.txt").write_text(text, encoding="utf-8")
    print(text, flush=True)
    return ok


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--selftest", type=Path, metavar="OUT", help="run the self-test, its report and pictures in OUT")
    ap.add_argument("--roms", type=Path, metavar="DIR", help="the folder holding ibara.zip: the whole self-test")
    ap.add_argument("--offscreen", action="store_true", help="no display: SDL's offscreen video, software renderer")
    a = ap.parse_args()
    if sys.platform != "darwin":
        print("this builds the Mac program: run it on a Mac", file=sys.stderr)
        return 2
    if not build() or not PROGRAM.is_file():
        print("FAIL  the build failed")
        return 1
    if not report():
        print("FAIL  the release was not made")
        return 1
    if a.selftest is None:
        return 0
    env = dict(os.environ)
    if a.offscreen:
        env.update(SDL_VIDEO_DRIVER="offscreen", SDL_RENDER_DRIVER="software")
    out = a.selftest.resolve()
    if a.roms is None:
        return run(sys.executable, str(TREE / "packaging" / "selftest_noroms.py"), str(PROGRAM), str(out), env=env)
    roms = a.roms.resolve()
    if not (roms / "ibara.zip").is_file():
        print(f"{roms} holds no ibara.zip", file=sys.stderr)
        return 2
    env.update(ROSEGARDEN_SELFTEST_ROMS=str(roms))
    env.pop("ROSEGARDEN_SELFTEST_GROUP", None)
    return run(str(PROGRAM), "--game", str(roms / "ibara.zip"), "--data", str(out / "data"), "--selftest", str(out),
               env=env)


if __name__ == "__main__":
    sys.exit(main())
