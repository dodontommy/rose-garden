"""The program's self-test gate: build RoseGarden.exe, run it hidden, check what it reports and the pictures it took.
Gate machinery: locked, changed only by a person.

`RoseGardenCheck.exe --game ZIP --data DIR --selftest OUT` (a copy of RoseGarden.exe, docs/spec/app.md) shows no
window and opens no sound device. It runs in groups (app/selftest-groups.txt), one process each, side by side.
It writes OUT/selftest.json: {"steps": [{"name": str, "ok": bool, "shot": "file.png" or null, "note": str}, ...]}.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

from PIL import Image

from ibtools import build, home, slots

REQUIRED = Path("app") / "selftest-steps.txt"  # one step name a line: the steps the program must report
GROUPS = Path("app") / "selftest-groups.txt"  # the groups they run in, and what each needs first
# The groups with a step that measures real time (pace-by-clock): they go before the other checks' processes, or a full
# PC holds the board under its speed and fails them.
BY_CLOCK = ("gadgets", "first-starts", "clip", "input-delay", "practice", "practice-boss", "replay-seek",
            "replay-seek-blk", "replay-seek-pink")
GROUP_SECONDS = 900  # the longest group takes about a quarter of this with every slot in use


def exe(tree: Path) -> Path:
    return build.program(tree)


def check_exe(tree: Path) -> Path:
    """The copy the self-test runs from (build.CHECK_EXE), so no process is named RoseGarden.exe for long."""
    return exe(tree) if os.name != "nt" else tree / "build" / "release" / build.CHECK_EXE


def _run(cmd: list[str], seconds: int, group: str = "") -> tuple[int | None, str]:
    low = getattr(subprocess, "ABOVE_NORMAL_PRIORITY_CLASS", 0) if group in BY_CLOCK else home.priority()
    # ROSEGARDEN_SELFTEST_ROMS: the folder holding this machine's ROM set zips (ibara.zip, ibarablk.zip...), so the
    # self-test can run its steps for the other games whose sets are there.
    env = {**os.environ, "ROSEGARDEN_SELFTEST_ROMS": str(home.local().romset.parent),
           "ROSEGARDEN_SELFTEST_GROUP": group}
    if sys.platform.startswith("linux"):
        env["SDL_VIDEO_DRIVER"] = "offscreen"  # no display there; drawn by its graphics chip, if it has one
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=seconds,
                           creationflags=low, env=env)
    except subprocess.TimeoutExpired:
        return None, "timed out"
    return r.returncode, (r.stderr or r.stdout).strip()[-400:]


def load_groups(tree: Path) -> dict[str, list[str]]:
    """app/selftest-groups.txt: each group of the self-test, and the groups that must have run before it."""
    groups: dict[str, list[str]] = {}
    for line in (tree / GROUPS).read_text(encoding="utf-8").splitlines():
        if line.strip() and not line.startswith("#"):
            name, _, needs = line.partition(":")
            groups[name.strip()] = needs.split()
    for name, needs in groups.items():
        for n in needs:
            if n not in groups:
                raise ValueError(f"{GROUPS.as_posix()}: {name} needs `{n}`, which is not a group")
    return groups


def with_needs(groups: dict[str, list[str]], only: list[str]) -> dict[str, list[str]]:
    wanted: set[str] = set()
    todo = list(only)
    while todo:
        name = todo.pop()
        if name not in groups:
            raise ValueError(f"no self-test group `{name}`; the groups are {', '.join(groups)}")
        if name not in wanted:
            wanted.add(name)
            todo += groups[name]
    return {n: needs for n, needs in groups.items() if n in wanted}


def run_groups(groups: dict[str, list[str]], play: Callable[[str], str | None]) -> dict[str, str | None]:
    """Every group as soon as those it needs are done, side by side. Each group's error, or None."""
    done: dict[str, str | None] = {}
    waiting, running = dict(groups), {}
    with ThreadPoolExecutor(len(groups)) as pool:
        while waiting or running:
            for name in [n for n, needs in waiting.items() if all(d in done for d in needs)]:
                failed = [d for d in waiting.pop(name) if done[d] is not None]
                if failed:
                    done[name] = f"not run: `{failed[0]}`, which it needs, failed"
                    break
                running[pool.submit(play, name)] = name
            else:
                if not running:
                    raise ValueError(f"{GROUPS.as_posix()}: {', '.join(waiting)} need each other")
                for future in wait(running, return_when=FIRST_COMPLETED).done:
                    done[running.pop(future)] = future.result()
    return done


def run(tree: Path, only: list[str] | None = None) -> int:
    """The whole self-test, or with ``only`` those groups and what they need: a worker's quick look, not the gate."""
    if not (tree / "app" / "CMakeLists.txt").is_file():
        print("PASS  no program yet (app/CMakeLists.txt is absent)")
        return 0
    cfg = home.local()
    try:
        groups = load_groups(tree)
        if only:
            groups = with_needs(groups, only)
    except (OSError, ValueError) as e:
        print(f"FAIL  {e}")
        return 1
    # On a Mac the release the group `release` checks holds both processors; a quick look needs only this one.
    if not build.build(tree, universal="release" in groups) or not exe(tree).is_file():
        print("FAIL  RoseGarden.exe was not built")
        return 1
    out = tree / "local" / "selftest"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    bad: list[str] = []
    steps: list[dict] = []
    with tempfile.TemporaryDirectory(prefix="ibara-smoke-") as tmp:
        program, data = str(check_exe(tree)), Path(tmp) / "data"

        def play(name: str) -> str | None:
            with slots.slot():
                start = time.monotonic()
                code, text = _run([program, "--game", str(cfg.romset), "--data", str(data),
                                   "--selftest", str(Path(tmp) / "out" / name)], GROUP_SECONDS, name)
            print(f"      {name}: {time.monotonic() - start:.0f} s", flush=True)
            return None if code == 0 else f"{'timed out' if code is None else f'exited {code}'}: {text}"

        code, text = _run([program, "--game", str(Path(tmp) / "missing.zip"), "--data", str(Path(tmp) / "d0"),
                           "--selftest", str(Path(tmp) / "s0")], 60)
        if code in (0, None):
            bad.append(f"a missing ROM set must end the self-test with an error, not {'a hang' if code is None else 0}")
        for name, error in run_groups(groups, play).items():
            if error is not None:
                bad.append(f"the self-test's group `{name}` {error}")
        for name in groups:
            part = Path(tmp) / "out" / name
            try:
                steps += json.loads((part / "selftest.json").read_text(encoding="utf-8"))["steps"]
            except (OSError, ValueError, KeyError, TypeError) as e:
                bad.append(f"the group `{name}` left no good selftest.json: {e}")
            for f in sorted(part.iterdir()) if part.is_dir() else ():
                if f.name == "selftest.json":
                    continue
                if (out / f.name).exists():
                    bad.append(f"two groups made a {f.name}")
                else:
                    shutil.move(f, out / f.name)
    (out / "selftest.json").write_text(json.dumps({"steps": steps}, indent=1, ensure_ascii=False), encoding="utf-8")
    names = [str(s.get("name")) for s in steps if isinstance(s, dict)]
    wanted = [n.strip() for n in (tree / REQUIRED).read_text(encoding="utf-8").splitlines() if n.strip()] \
        if (tree / REQUIRED).is_file() else []
    if only:
        wanted = []
    elif not wanted:
        bad.append(f"{REQUIRED.as_posix()} lists no steps")
    for n in wanted:
        if n not in names:
            bad.append(f"step `{n}` was not reported")
    for n in sorted({n for n in names if names.count(n) > 1}):
        bad.append(f"step `{n}` was reported twice")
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
        part = f" of {', '.join(groups)} alone: not the gate" if only else ""
        print(f"PASS  {len(steps)} steps{part}; pictures in {out}")
    return 1 if bad else 0
