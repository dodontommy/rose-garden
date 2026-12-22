"""The program's self-test gate: build RoseGarden.exe, run it hidden, check what it reports and the pictures it took.
Gate machinery: locked, changed only by a person.

`RoseGardenCheck.exe --game ZIP --data DIR --selftest OUT` (a copy of RoseGarden.exe, docs/spec/app.md) shows no
window and opens no sound device.
It writes OUT/selftest.json: {"steps": [{"name": str, "ok": bool, "shot": "file.png" or null, "note": str}, ...]}.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

from PIL import Image

from ibtools import build, home

REQUIRED = Path("app") / "selftest-steps.txt"  # one step name a line: the steps the program must report


def exe(tree: Path) -> Path:
    return tree / "build" / "release" / "RoseGarden.exe"


def check_exe(tree: Path) -> Path:
    """The copy the self-test runs from (build.CHECK_EXE), so no process is named RoseGarden.exe for long."""
    return tree / "build" / "release" / build.CHECK_EXE


def _run(cmd: list[str], seconds: int) -> tuple[int | None, str]:
    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    # ROSEGARDEN_SELFTEST_ROMS: the folder holding this machine's ROM set zips (ibara.zip, ibarablk.zip...), so the
    # self-test can run its steps for the other games whose sets are there.
    env = {**os.environ, "ROSEGARDEN_SELFTEST_ROMS": str(home.local().romset.parent)}
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=seconds,
                           creationflags=low, env=env)
    except subprocess.TimeoutExpired:
        return None, "timed out"
    return r.returncode, (r.stderr or r.stdout).strip()[-400:]


def run(tree: Path) -> int:
    if not (tree / "app" / "CMakeLists.txt").is_file():
        print("PASS  no program yet (app/CMakeLists.txt is absent)")
        return 0
    cfg = home.local()
    if not build.build(tree) or not exe(tree).is_file():
        print("FAIL  RoseGarden.exe was not built")
        return 1
    out = tree / "local" / "selftest"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    bad: list[str] = []
    with tempfile.TemporaryDirectory(prefix="ibara-smoke-") as tmp:
        program = str(check_exe(tree))
        code, text = _run([program, "--game", str(Path(tmp) / "missing.zip"), "--data", str(Path(tmp) / "d0"),
                           "--selftest", str(Path(tmp) / "s0")], 60)
        if code in (0, None):
            bad.append(f"a missing ROM set must end the self-test with an error, not {'a hang' if code is None else 0}")
        code, text = _run([program, "--game", str(cfg.romset), "--data", str(Path(tmp) / "data"),
                           "--selftest", str(out)], 1800)
        if code != 0:
            bad.append(f"the self-test {'timed out' if code is None else f'exited {code}'}: {text}")
    steps: list[dict] = []
    try:
        steps = json.loads((out / "selftest.json").read_text(encoding="utf-8"))["steps"]
    except (OSError, ValueError, KeyError, TypeError) as e:
        bad.append(f"selftest.json is missing or malformed: {e}")
    names = [str(s.get("name")) for s in steps if isinstance(s, dict)]
    wanted = [n.strip() for n in (tree / REQUIRED).read_text(encoding="utf-8").splitlines() if n.strip()] \
        if (tree / REQUIRED).is_file() else []
    if not wanted:
        bad.append(f"{REQUIRED.as_posix()} lists no steps")
    for n in wanted:
        if n not in names:
            bad.append(f"step `{n}` was not reported")
    for s in steps:
        name = s.get("name")
        if s.get("ok") is not True:
            bad.append(f"step `{name}` failed: {s.get('note', '')}")
        shot = s.get("shot")
        if shot:
            try:
                with Image.open(out / shot) as im:
                    colours = len(im.convert("RGB").getcolors(1 << 24) or ())
                    if im.width < 320 or im.height < 240 or colours < 16:
                        bad.append(f"step `{name}`: {shot} is {im.width}x{im.height} with {colours} colours: blank?")
            except OSError as e:
                bad.append(f"step `{name}`: {shot} is not a picture: {e}")
        print(f"{'ok  ' if s.get('ok') is True else 'BAD '} {name}  {shot or ''}  {s.get('note', '')}")
    for b in bad:
        print(f"FAIL  {b}")
    if not bad:
        print(f"PASS  {len(steps)} steps; pictures in {out}")
    return 1 if bad else 0
