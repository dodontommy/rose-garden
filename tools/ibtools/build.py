"""Build the C++ tree with MSVC and Ninja (on a Mac: Apple Clang; on Linux: GCC). Gate machinery: locked, changed only
by a person."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

from ibtools import home, slots

JOBS = max(1, (os.cpu_count() or 2) // 2)  # half the cores: three tasks may build at once


def runner_exe(tree: Path) -> Path:
    return tree / "build" / "release" / ("ibara-headless.exe" if os.name == "nt" else "ibara-headless")


def msvc_environment() -> dict[str, str]:
    if os.name != "nt":
        return dict(os.environ)
    program_files = os.environ.get("PROGRAMFILES(X86)", "C:\\Program Files (x86)")
    vswhere = Path(program_files) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        raise home.InfraError(f"vswhere.exe not found at {vswhere}")
    found = subprocess.run(
        [str(vswhere), "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-property", "installationPath"], capture_output=True, text=True)
    vcvars = Path(found.stdout.strip()) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    if not found.stdout.strip() or not vcvars.is_file():
        raise home.InfraError("MSVC x64 tools are not installed")
    captured = subprocess.run(f'cmd.exe /d /s /c ""{vcvars}" >nul && set"', capture_output=True, text=True)
    if captured.returncode != 0:
        raise home.InfraError("vcvars64.bat failed")
    env: dict[str, str] = {}
    for line in captured.stdout.splitlines():
        key, sep, value = line.partition("=")
        if sep and key:
            env[key] = value
    return env


CHECK_EXE = "RoseGardenCheck.exe"  # the copy of RoseGarden.exe the checks and the workers run


def program(tree: Path) -> Path:
    """RoseGarden as the build leaves it."""
    out = tree / "build" / "release"
    if sys.platform == "darwin":
        return out / "RoseGarden.app" / "Contents" / "MacOS" / "RoseGarden"
    return out / ("RoseGarden.exe" if os.name == "nt" else "RoseGarden")


def build_unix(tree: Path, universal: bool) -> bool:
    """For the owner's Mac or Linux machine. A Mac's program is for its own processor, or for both, as
    packaging/macos/build.py makes the release (the self-test's group `release` checks that). ccache, where it is there,
    keeps what other worktrees built."""
    archs = "arm64;x86_64" if universal else os.uname().machine
    apple = [f"-DCMAKE_OSX_ARCHITECTURES={archs}", "-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0"]
    kept = shutil.which("ccache") is not None
    cache = [f"-DCMAKE_{language}_COMPILER_LAUNCHER=ccache" for language in ("C", "CXX") if kept]
    env = {**os.environ, "CCACHE_BASEDIR": str(tree), "CCACHE_NOHASHDIR": "1"}
    out = tree / "build" / "release"
    steps = (
        ["cmake", "-S", str(tree), "-B", str(out), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         *(apple if sys.platform == "darwin" else []), *cache,
         f"-DIBARA_ROM_DIR={home.rom_dir().as_posix()}"],
        ["cmake", "--build", str(out), "-j", str(JOBS)],
    )
    for step in steps:
        r = subprocess.run(["nice", "-n", "10", *step], capture_output=True, text=True, env=env)
        if r.returncode != 0:
            print((r.stdout + r.stderr)[-4000:])
            return False
    # The names the workers are allowed to run and are told of, for one that works here.
    for name, target in ((CHECK_EXE, program(tree)), ("ibara-headless.exe", out / "ibara-headless")):
        script = out / name
        script.write_text(f'#!/bin/sh\nexec "{target}" "$@"\n', encoding="utf-8")
        script.chmod(0o755)
    return True


def build(tree: Path, universal: bool = False) -> bool:
    """`build_alone`, one at a time in a tree: the gates run side by side, and more than one builds first."""
    with slots.alone(tree / "build" / "build.lock"):
        return build_alone(tree, universal)


def build_alone(tree: Path, universal: bool) -> bool:
    """Configure and build (``universal``: a Mac's program for both processors). True when the build succeeded.
    Raises InfraError when the toolchain is missing."""
    if os.name != "nt":
        return build_unix(tree, universal)
    env = msvc_environment()
    path = next((v for k, v in env.items() if k.lower() == "path"), "")
    cmake = shutil.which("cmake.exe", path=path)
    if cmake is None or shutil.which("ninja.exe", path=path) is None or shutil.which("cl.exe", path=path) is None:
        raise home.InfraError("cmake, ninja or cl is not on the MSVC environment's PATH")
    out = tree / "build" / "release"
    low = home.priority()
    steps = (
        [cmake, "-S", str(tree), "-B", str(out), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         f"-DIBARA_ROM_DIR={home.rom_dir().as_posix()}"],
        [cmake, "--build", str(out), "-j", str(JOBS)],
    )
    for step in steps:
        r = subprocess.run(step, env=env, capture_output=True, text=True, creationflags=low)
        if r.returncode != 0:
            print((r.stdout + r.stderr)[-4000:])
            return False
    # The checks run the program from a copy under another name: RecompLauncher refuses to start the owner's own
    # RoseGarden.exe while a process of that name is running.
    made, copy = out / "RoseGarden.exe", out / CHECK_EXE
    if made.is_file():
        new, old = made.stat(), copy.stat() if copy.is_file() else None
        # Left alone when it is the same: another gate of this tree may be running it.
        if old is None or (old.st_size, old.st_mtime_ns) != (new.st_size, new.st_mtime_ns):
            shutil.copy2(made, copy)
    return True
