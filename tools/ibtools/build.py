"""Build the C++ tree with MSVC and Ninja. Gate machinery: locked, changed only by a person."""

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

from ibtools import home

JOBS = max(1, (os.cpu_count() or 2) // 2)  # half the cores: three tasks may build at once


def runner_exe(tree: Path) -> Path:
    return tree / "build" / "release" / "ibara-headless.exe"


def msvc_environment() -> dict[str, str]:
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


def build(tree: Path) -> bool:
    """Configure and build. True when the build succeeded. Raises InfraError when the toolchain is missing."""
    env = msvc_environment()
    path = next((v for k, v in env.items() if k.lower() == "path"), "")
    cmake = shutil.which("cmake.exe", path=path)
    if cmake is None or shutil.which("ninja.exe", path=path) is None or shutil.which("cl.exe", path=path) is None:
        raise home.InfraError("cmake, ninja or cl is not on the MSVC environment's PATH")
    out = tree / "build" / "release"
    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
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
    if (out / "RoseGarden.exe").is_file():
        shutil.copy2(out / "RoseGarden.exe", out / CHECK_EXE)
    return True
