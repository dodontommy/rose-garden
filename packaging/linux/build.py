"""Builds Rose Garden for Linux x86_64 in a container, packs its release, and runs its self-test there.

    uv run python packaging/linux/build.py [--compiler gcc|clang] [--recomp-check] [--package]
                                           [--selftest OUT [--roms DIR] [--only GROUP...]]

Docker Desktop (Linux containers) runs Ubuntu 22.04 (packaging/linux/Dockerfile), so the program needs no glibc newer
than 2.35. The tree is mounted read-only; the build goes to build/linux/<compiler>/ (git-ignored), with at most 8
jobs at low priority. With --selftest the program's own hidden self-test runs in the container, its groups
(app/selftest-groups.txt) side by side as `ibara smoke` runs them, at most 8 at once, with no display (SDL's offscreen
video and its software renderer), the ROM set folder mounted read-only and the data folder a Docker volume made for
the run and removed after it: nothing of a ROM set reaches the tree or an image layer. OUT gets selftest.json and the
pictures. Exits non-zero when the build or any step fails.

With --package (and always with --selftest, whose group `release` checks it) the release is made from the build, in
the container with no network, into build/linux/<compiler>/package/: packaging/make_release.cmake -DSYSTEM=linux
stages the one folder, packaging/linux/package.py packs it as RoseGarden-<version>-linux-x86_64.tar.gz and
RoseGarden-<version>-linux-x86_64.AppImage, each with its .sha256. appimagetool, the AppImage runtime and the
runtime's licence texts are fetched first (TOOLS: each at a pinned version, its SHA-256 checked) into
build/linux/tools/ and mounted read-only. The ldd of the packed program (from the tarball, unpacked) is printed and
kept in package-ldd.txt.

With --selftest and no --roms, only the steps that need no ROM set run (as the CI workflow runs them: no game data is
on GitHub): the start that asks for a set and the group `release` (packaging/selftest_noroms.py).

With --recomp-check, after the build: the recompiler's own made-up programs under its proof, in the container with no
network (packaging/recomp_check.py; no ROM set), as the CI workflow runs them.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request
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
# What packing the AppImage takes, each fetched at a pinned version and checked by its SHA-256 (name, URL, SHA-256).
# appimagetool makes the AppImage and is not in it; the runtime starts the AppImage file, so it and the licence texts
# of what it links statically ship (licences/AppImage-runtime.txt, THIRD_PARTY.md). The type2-runtime release's own
# scripts name the versions of what it links: libfuse 3.15.0, squashfuse 0.5.2, and Alpine 3.21's musl 1.2.5, zstd
# 1.5.6 and zlib 1.3.1. musl's text is taken from a GitHub mirror of its repository (git.musl-libc.org did not
# answer), its SHA-256 pinned.
TOOLS = (
    ("appimagetool-x86_64.AppImage",
     "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage",
     "ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0"),
    ("runtime-x86_64", "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64",
     "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d"),
    ("type2-runtime.LICENSE", "https://raw.githubusercontent.com/AppImage/type2-runtime/20251108/LICENSE",
     "aa154fc9070614bbe7921f89db11efd1dba7a1f3a41685958110e2230f9c0ca1"),
    ("musl.COPYRIGHT", "https://raw.githubusercontent.com/kraj/musl/v1.2.5/COPYRIGHT",
     "f9bc4423732350eb0b3f7ed7e91d530298476f8fec0c6c427a1c04ade22655af"),
    ("squashfuse.LICENSE", "https://raw.githubusercontent.com/vasi/squashfuse/0.5.2/LICENSE",
     "9e909cc8a8ba27b1a649c964cf9eda37de911f3138c2b64e6d2f01703904ac13"),
    ("zstd.LICENSE", "https://raw.githubusercontent.com/facebook/zstd/v1.5.6/LICENSE",
     "7055266497633c9025b777c78eb7235af13922117480ed5c674677adc381c9d8"),
    ("zlib.LICENSE", "https://raw.githubusercontent.com/madler/zlib/v1.3.1/LICENSE",
     "845efc77857d485d91fb3e0b884aaa929368c717ae8186b66fe1ed2495753243"),
    ("libfuse.LGPL2.txt", "https://raw.githubusercontent.com/libfuse/libfuse/fuse-3.15.0/LGPL2.txt",
     "dc626520dcd53a22f727af3ee42c770e56c97a64fe3adb063799d8ab032fe551"),
)


def docker(*args: str, capture: bool = True, timeout: int | None = None) -> subprocess.CompletedProcess:
    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    return subprocess.run(["docker", *args], capture_output=capture, text=True, encoding="utf-8", errors="replace",
                          creationflags=low, timeout=timeout)


def bind(source: Path, target: str, readonly: bool = False) -> list[str]:
    return ["--mount", f"type=bind,source={source.resolve().as_posix()},target={target}" + (",readonly" if readonly
                                                                                              else "")]


def give_back(tag: str, folder: Path) -> None:
    """The containers run as root: on a Linux host (GitHub's runners) what they wrote in a bind-mounted folder is
    root's, and the host's user could not move or remove it. Gives `folder` and all in it back to this process's
    user. Docker Desktop on Windows keeps no such owner: nothing to do there."""
    if not hasattr(os, "getuid") or not folder.is_dir():
        return
    r = docker("run", "--rm", "--network", "none", *bind(folder, "/give"), tag,
               "chown", "-R", f"{os.getuid()}:{os.getgid()}", "/give")
    if r.returncode != 0:
        print(f"WARNING  {folder} could not be given back to this user: {(r.stderr or r.stdout).strip()[-300:]}")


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
    cpus = min(JOBS, os.cpu_count() or 1)  # Docker refuses more than the machine has (GitHub's runners have 4)
    r = docker("run", "--rm", "--cpus", str(cpus), *bind(TREE, "/src", True), *bind(out, "/build"), tag,
               "sh", "-c", script, capture=False)
    print(f"build with {compiler}: {'ok' if r.returncode == 0 else 'FAILED'} in {time.monotonic() - start:.0f} s",
          flush=True)
    give_back(tag, out)
    return r.returncode == 0


def recomp_check(tag: str, out: Path) -> bool:
    """The recompiler's own programs under its proof (packaging/recomp_check.py), in the container, with no network
    and no ROM set: the build's ibara-recomp-check, as the CI workflow runs it on every system."""
    script = "nice -n 10 python3 /src/packaging/recomp_check.py /build/ibara-recomp-check"
    r = docker("run", "--rm", "--network", "none", *bind(TREE, "/src", True), *bind(out, "/build", True), tag,
               "sh", "-c", script, capture=False)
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


def version() -> str:
    return (TREE / "app" / "VERSION").read_text(encoding="utf-8").split()[0]


def fetch_tools(folder: Path) -> bool:
    """TOOLS into `folder`, each fetched once and checked by its SHA-256 every time."""
    folder.mkdir(parents=True, exist_ok=True)
    ok = True
    for name, url, sha in TOOLS:
        path = folder / name
        if path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() == sha:
            continue
        print(f"fetching {url}", flush=True)
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "rose-garden-build"})
            with urllib.request.urlopen(req, timeout=120) as r:
                body = r.read()
        except OSError as e:
            print(f"FAIL  {url} could not be fetched: {e}")
            ok = False
            continue
        got = hashlib.sha256(body).hexdigest()
        if got != sha:
            print(f"FAIL  {url} has SHA-256 {got}, not the pinned {sha}")
            ok = False
            continue
        path.write_bytes(body)
    return ok


def package(tag: str, out: Path, tools: Path) -> bool:
    """The tarball and the AppImage, each with its .sha256, in out/package; then the packed program's ldd."""
    v = version()
    script = ("set -e; cmake -DSYSTEM=linux -DBUILD_DIR=/build -DOUT_DIR=/build/package "
              "-P /src/packaging/make_release.cmake && "
              f"python3 /src/packaging/linux/package.py /build/package/stage /build/package /tools {v}")
    r = docker("run", "--rm", "--network", "none", *bind(TREE, "/src", True), *bind(out, "/build"),
               *bind(tools, "/tools", True), tag, "sh", "-c", script, capture=False)
    give_back(tag, out)
    if r.returncode != 0:
        return False
    # The program as packed: unpacked from the tarball in the container, as a player would.
    ldd = (f"set -e; mkdir /tmp/r && tar -xzf /build/package/RoseGarden-{v}-linux-x86_64.tar.gz -C /tmp/r && "
           "ls -l /tmp/r/RoseGarden && ldd /tmp/r/RoseGarden && echo && echo 'newest glibc symbol:' && "
           "objdump -T /tmp/r/RoseGarden | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1")
    r = docker("run", "--rm", "--network", "none", *bind(out, "/build", True), tag, "sh", "-c", ldd)
    text = r.stdout + r.stderr
    (out / "package-ldd.txt").write_text(text, encoding="utf-8")
    print("the packed program (unpacked from the tarball):")
    print(text, flush=True)
    for ext in ("tar.gz", "AppImage"):
        f = out / "package" / f"RoseGarden-{v}-linux-x86_64.{ext}"
        if not f.is_file():
            print(f"FAIL  {f.name} was not made")
            return False
        sha = hashlib.sha256(f.read_bytes()).hexdigest()
        print(f"{f.name}  {f.stat().st_size} bytes  sha256 {sha}")
        print(f"  {f.name}.sha256: {(f.parent / (f.name + '.sha256')).read_bytes()!r}")
    return r.returncode == 0 and "not found" not in text


def selftest_noroms(tag: str, build_dir: Path, report: Path) -> int:
    """The steps that need no ROM set (packaging/selftest_noroms.py), in the container: its two starts, its check."""
    spec = importlib.util.spec_from_file_location("selftest_noroms", TREE / "packaging" / "selftest_noroms.py")
    noroms = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(noroms)
    shutil.rmtree(report, ignore_errors=True)
    report.mkdir(parents=True)
    codes: dict[str, int | None] = {}
    printed: dict[str, str] = {}
    for name, group in noroms.STARTS:
        volume = f"rosegarden-selftest-{uuid.uuid4().hex[:12]}"
        docker("volume", "create", volume)
        try:
            r = docker("run", "--rm", "--network", "none", *bind(build_dir, "/build", True), *bind(report, "/out"),
                       "--mount", f"type=volume,source={volume},target=/data", "-e", "SDL_VIDEO_DRIVER=offscreen",
                       "-e", "SDL_RENDER_DRIVER=software", "-e", f"ROSEGARDEN_SELFTEST_GROUP={group}", tag,
                       "nice", "-n", "10", "/build/RoseGarden", "--data", "/data", "--selftest", f"/out/{name}",
                       timeout=GROUP_SECONDS)
            codes[name] = r.returncode
            printed[name] = (r.stdout or "") + (r.stderr or "")
            if r.returncode != 0:
                print((r.stderr or r.stdout)[-2000:])
        except subprocess.TimeoutExpired:
            codes[name] = None
        finally:
            docker("volume", "rm", "-f", volume)
    give_back(tag, report)  # what the container made there, the host's user's to change and remove
    return noroms.check(report, codes, printed)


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
        give_back(tag, report)  # the pictures are moved out of the folders the containers made, and those removed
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
        if n not in names and not only:  # with --only, the groups asked for alone: not the whole list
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
    for b in bad:
        print(f"FAIL  {b}")
    print(f"{len(steps)} steps, {failed} failed, of the {len(windows)} in {smoke.REQUIRED.as_posix()}; on Linux "
          f"manifest-valid and release-zip-contents check the tarball and the AppImage; pictures in {report}")
    if not bad:
        print("PASS")
    return 1 if bad else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--compiler", choices=sorted(COMPILERS), default="gcc")
    ap.add_argument("--package", action="store_true",
                    help="make the tarball and the AppImage, each with its .sha256, in build/linux/<compiler>/package")
    ap.add_argument("--selftest", type=Path, metavar="OUT", help="make the release and run the self-test, its report "
                    "and pictures in OUT")
    ap.add_argument("--roms", type=Path, metavar="DIR", help="the folder holding ibara.zip (ibarablk.zip, "
                    "pinkswts.zip beside it); mounted read-only. Without it --selftest runs only the steps that "
                    "need no ROM set")
    ap.add_argument("--only", nargs="+", default=[], metavar="GROUP",
                    help="run only these groups of the self-test (with the groups they need), as `ibara smoke --only`")
    ap.add_argument("--recomp-check", action="store_true",
                    help="after the build, the recompiler's own programs under its proof in the container "
                    "(packaging/recomp_check.py; no ROM set)")
    a = ap.parse_args()
    info = docker("info", "--format", "{{.OSType}}")
    if info.returncode != 0 or info.stdout.strip() != "linux":
        print(f"Docker Desktop with Linux containers is needed: `docker info` says "
              f"{(info.stderr or info.stdout).strip()[-400:]}", file=sys.stderr)
        return home.INFRA
    if a.selftest is not None:
        a.package = True  # the group `release` checks the release
        if a.roms is not None and not (a.roms / "ibara.zip").is_file():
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
    if a.recomp_check and not recomp_check(tag, out):
        print("FAIL  the recompiler's proof found a difference or did not run")
        return 1
    if a.package:
        tools = TREE / "build" / "linux" / "tools"
        if not fetch_tools(tools):
            return home.INFRA
        if not package(tag, out, tools):
            print("FAIL  the release could not be packed")
            return 1
    if a.selftest is None:
        return 0
    if a.roms is None:
        return selftest_noroms(tag, out, a.selftest.resolve())
    try:
        return selftest(tag, out, a.selftest.resolve(), a.roms.resolve(), a.only)
    except ValueError as e:  # a group that is not one, or groups that need each other
        print(f"FAIL  {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
