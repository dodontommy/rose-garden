"""Builds Rose Garden for Linux x86_64 in a container, and runs its self-test there.

    uv run python packaging/linux/build.py [--compiler gcc|clang] [--selftest OUT --roms DIR [--only GROUP...]]

Docker Desktop (Linux containers) runs Ubuntu 22.04 (packaging/linux/Dockerfile), so the program needs no glibc newer
than 2.35. The tree is mounted read-only; the build goes to build/linux/<compiler>/ (git-ignored), with at most 8
jobs at low priority. With --selftest the program's own hidden self-test runs in the container, its groups
(app/selftest-groups.txt) side by side as `ibara smoke` runs them, at most 8 at once, with no display (SDL's offscreen
video and its software renderer), the ROM set folder mounted read-only and the data folder a Docker volume made for
the run and removed after it: nothing of a ROM set reaches the tree or an image layer. OUT gets selftest.json and the
pictures. Exits non-zero when the build or any step fails.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import time
import uuid
from pathlib import Path

from ibtools import home, slots, smoke
from PIL import Image

TREE = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
JOBS = 8
# SDL's software renderer draws every 1920 x 1080 frame on the CPU: a group takes several times as long as on Windows.
GROUP_SECONDS = 4 * smoke.GROUP_SECONDS
COMPILERS = {"gcc": ("gcc-12", "g++-12"), "clang": ("clang-15", "clang++-15")}
# The steps the Linux self-test does not run: they are about the Windows release zip, which a Linux build does not
# make. Every other step of app/selftest-steps.txt must be reported, and ok.
WINDOWS_ZIP_STEPS = {
    "manifest-valid": "checks recomplauncher.json as packed in RoseGarden-<version>-windows-x64.zip",
    "release-zip-contents": "unpacks the Windows zip, checks its files, DLL imports and .sha256, and starts the "
                            "RoseGarden.exe in it from a folder Windows' access list makes read-only",
}


def docker(*args: str, capture: bool = True, timeout: int | None = None) -> subprocess.CompletedProcess:
    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    return subprocess.run(["docker", *args], capture_output=capture, text=True, encoding="utf-8", errors="replace",
                          creationflags=low, timeout=timeout)


def bind(source: Path, target: str, readonly: bool = False) -> list[str]:
    return ["--mount", f"type=bind,source={source.resolve().as_posix()},target={target}" + (",readonly" if readonly
                                                                                              else "")]


def image() -> str | None:
    """The build image, made once for each version of the Dockerfile."""
    text = (HERE / "Dockerfile").read_bytes()
    tag = "rosegarden-linux-build:" + hashlib.sha256(text).hexdigest()[:12]
    if docker("image", "inspect", tag).returncode == 0:
        return tag
    print(f"making the build image {tag}", flush=True)
    r = docker("build", "-t", tag, "-f", str(HERE / "Dockerfile"), str(HERE), capture=False)
    return tag if r.returncode == 0 else None


def build(tag: str, compiler: str, out: Path) -> bool:
    cc, cxx = COMPILERS[compiler]
    out.mkdir(parents=True, exist_ok=True)
    script = (f"set -e; nice -n 10 cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release "
              f"-DCMAKE_C_COMPILER={cc} -DCMAKE_CXX_COMPILER={cxx} && "
              f"nice -n 10 cmake --build /build -j {JOBS} -- -k 0")
    start = time.monotonic()
    r = docker("run", "--rm", "--cpus", str(JOBS), *bind(TREE, "/src", True), *bind(out, "/build"), tag,
               "sh", "-c", script, capture=False)
    print(f"build with {compiler}: {'ok' if r.returncode == 0 else 'FAILED'} in {time.monotonic() - start:.0f} s",
          flush=True)
    return r.returncode == 0


def libraries(tag: str, out: Path) -> bool:
    """What the program needs at start (ldd), and the newest glibc symbol version it asks for."""
    script = ("ldd /build/RoseGarden; echo; echo 'newest glibc symbol:'; "
              "objdump -T /build/RoseGarden | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1")
    r = docker("run", "--rm", "--network", "none", *bind(out, "/build", True), tag, "sh", "-c", script)
    text = r.stdout + r.stderr
    (out / "ldd.txt").write_text(text, encoding="utf-8")
    print(text, flush=True)
    return r.returncode == 0 and "not found" not in text


def selftest(tag: str, build_dir: Path, report: Path, roms: Path, only: list[str]) -> int:
    groups = smoke.load_groups(TREE)
    if only:
        groups = smoke.with_needs(groups, only)
    shutil.rmtree(report, ignore_errors=True)
    raw = report / "groups"
    raw.mkdir(parents=True)
    volume = f"rosegarden-selftest-{uuid.uuid4().hex[:12]}"
    if docker("volume", "create", volume).returncode != 0:
        print("FAIL  cannot make the data volume")
        return 1
    # No display and no sound device: SDL's offscreen video with its software renderer (the frames are the program's
    # own, drawn by SDL's renderer into memory), and the dummy audio driver the self-test asks for itself.
    env = ["-e", "SDL_VIDEO_DRIVER=offscreen", "-e", "SDL_RENDER_DRIVER=software",
           "-e", "ROSEGARDEN_SELFTEST_ROMS=/roms"]
    # The owner's replays (drop_selftest.cpp), found as the program finds them run from the tree on Windows: a folder
    # `_owner-replays` in the tree or above it. Mounted read-only; nothing of it is copied.
    owner = next((p / "_owner-replays" for p in (TREE, *TREE.parents) if (p / "_owner-replays").is_dir()), None)
    mounts = [*bind(build_dir, "/build", True), *bind(roms, "/roms", True)]
    if owner is not None:
        mounts += bind(owner, "/owner-replays", True)
        env += ["-e", "ROSEGARDEN_OWNER_REPLAYS=/owner-replays"]
    common = ["run", "--rm", "--network", "none", *mounts,
              "--mount", f"type=volume,source={volume},target=/data", *bind(raw, "/out"), *env, tag]
    bad: list[str] = []
    try:
        def play(name: str) -> str | None:
            with slots.slot():
                start = time.monotonic()
                container = f"{volume}-{name}"
                try:
                    r = docker(*common[:-1], "--name", container, "-e", f"ROSEGARDEN_SELFTEST_GROUP={name}",
                               common[-1], "nice", "-n", "10", "/build/RoseGarden", "--game", "/roms/ibara.zip",
                               "--data", "/data", "--selftest", f"/out/{name}", timeout=GROUP_SECONDS)
                except subprocess.TimeoutExpired:
                    docker("rm", "-f", container)
                    return f"timed out after {GROUP_SECONDS} s"
            print(f"      {name}: {time.monotonic() - start:.0f} s", flush=True)
            return None if r.returncode == 0 else f"exited {r.returncode}: {(r.stderr or r.stdout).strip()[-400:]}"

        r = docker(*common, "/build/RoseGarden", "--game", "/data/missing.zip", "--data", "/data/d0",
                   "--selftest", "/out/s0", timeout=60)
        if r.returncode == 0:
            bad.append("a missing ROM set must end the self-test with an error, not 0")
        shutil.rmtree(raw / "s0", ignore_errors=True)
        for name, error in smoke.run_groups(groups, play).items():
            if error is not None:
                bad.append(f"the self-test's group `{name}` {error}")
    finally:
        docker("volume", "rm", "-f", volume)
    steps: list[dict] = []
    for name in groups:
        part = raw / name
        try:
            steps += json.loads((part / "selftest.json").read_text(encoding="utf-8"))["steps"]
        except (OSError, ValueError, KeyError, TypeError) as e:
            bad.append(f"the group `{name}` left no good selftest.json: {e}")
        for f in sorted(part.iterdir()) if part.is_dir() else ():
            if f.name == "selftest.json":
                continue
            if (report / f.name).exists():
                bad.append(f"two groups made a {f.name}")
            else:
                shutil.move(f, report / f.name)
    shutil.rmtree(raw, ignore_errors=True)
    (report / "selftest.json").write_text(json.dumps({"steps": steps}, indent=1, ensure_ascii=False),
                                          encoding="utf-8")
    names = [str(s.get("name")) for s in steps if isinstance(s, dict)]
    windows = [n.strip() for n in (TREE / smoke.REQUIRED).read_text(encoding="utf-8").splitlines() if n.strip()]
    for n in windows:
        if n in WINDOWS_ZIP_STEPS:
            if n in names:
                bad.append(f"step `{n}` is about the Windows zip, yet the Linux self-test reported it")
        elif n not in names and not only:  # with --only, the groups asked for alone: not the whole list
            bad.append(f"step `{n}` was not reported")
    for n in sorted(set(names) - set(windows)):
        bad.append(f"step `{n}` is not in {smoke.REQUIRED.as_posix()}")
    for n in sorted({n for n in names if names.count(n) > 1}):
        bad.append(f"step `{n}` was reported twice")
    failed = 0
    for s in steps:
        if s.get("ok") is not True:
            failed += 1
            bad.append(f"step `{s.get('name')}` failed: {s.get('note', '')}")
        # Each step's picture as `ibara smoke` checks it: there, and a real frame (offscreen and software-drawn here).
        shot = s.get("shot")
        if shot:
            try:
                with Image.open(report / shot) as im:
                    colours = len(im.convert("RGB").getcolors(1 << 24) or ())
                    if im.width < 320 or im.height < 240 or colours < 16:
                        bad.append(f"step `{s.get('name')}`: {shot} is {im.width}x{im.height} with {colours} "
                                   f"colours: blank?")
            except OSError as e:
                bad.append(f"step `{s.get('name')}`: {shot} is not a picture: {e}")
        print(f"{'ok  ' if s.get('ok') is True else 'BAD '} {s.get('name')}  {s.get('shot') or ''}  "
              f"{s.get('note', '')}")
    for n, why in WINDOWS_ZIP_STEPS.items():
        print(f"not on Linux: {n} ({why})")
    for b in bad:
        print(f"FAIL  {b}")
    print(f"{len(steps)} steps, {failed} failed; of the {len(windows)} Windows steps, {len(WINDOWS_ZIP_STEPS)} are "
          f"the Windows zip's; pictures in {report}")
    if not bad:
        print("PASS")
    return 1 if bad else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--compiler", choices=sorted(COMPILERS), default="gcc")
    ap.add_argument("--selftest", type=Path, metavar="OUT", help="run the self-test, its report and pictures in OUT")
    ap.add_argument("--roms", type=Path, metavar="DIR", help="the folder holding ibara.zip (ibarablk.zip, "
                    "pinkswts.zip beside it); mounted read-only")
    ap.add_argument("--only", nargs="+", default=[], metavar="GROUP",
                    help="run only these groups of the self-test (with the groups they need), as `ibara smoke --only`")
    a = ap.parse_args()
    info = docker("info", "--format", "{{.OSType}}")
    if info.returncode != 0 or info.stdout.strip() != "linux":
        print(f"Docker Desktop with Linux containers is needed: `docker info` says "
              f"{(info.stderr or info.stdout).strip()[-400:]}", file=sys.stderr)
        return home.INFRA
    if a.selftest is not None:
        if a.roms is None:
            ap.error("--selftest needs --roms DIR")
        if not (a.roms / "ibara.zip").is_file():
            print(f"{a.roms} holds no ibara.zip", file=sys.stderr)
            return home.INFRA
    tag = image()
    if tag is None:
        print("FAIL  the build image could not be made")
        return 1
    out = TREE / "build" / "linux" / a.compiler
    if not build(tag, a.compiler, out) or not (out / "RoseGarden").is_file():
        print("FAIL  the build failed")
        return 1
    if not libraries(tag, out):
        print("FAIL  the program needs a library that is not there")
        return 1
    if a.selftest is None:
        return 0
    try:
        return selftest(tag, out, a.selftest.resolve(), a.roms.resolve(), a.only)
    except ValueError as e:  # a group that is not one, or groups that need each other
        print(f"FAIL  {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
