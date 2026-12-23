"""The self-test's steps that need no ROM set, as the CI workflow runs them (no game data is on GitHub).

    python packaging/selftest_noroms.py PROGRAM OUT

Two starts of the program (`--selftest`, hidden), each with a data folder of its own under OUT and no --game: the
start that asks for a ROM set (the screens before one), and the group `release`, which checks the release the build
packed (the Windows zip, the Linux tarball and AppImage, or the two Mac zips: packaging/macos/build.py runs this with
the app's program, RoseGarden.app/Contents/MacOS/RoseGarden) and starts its unpacked program as the launcher's Play on
the release with no set chosen. Each start's selftest.json is merged into OUT/selftest.json with the pictures copied
beside it. Exits 1 when a start fails or reports no step (a start that could not open its window tested nothing: it
is named with what it printed), a step is not ok, a step's picture is missing or blank, or a step it must report is
not there. Python's standard library alone: the Windows job runs it before anything is installed;
packaging/linux/build.py runs the same two starts in its container and checks them with check() below.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

# (name, ROSEGARDEN_SELFTEST_GROUP): the two starts.
STARTS = (("noset", ""), ("release", "release"))
# What each must report at the least.
MUST = ("no-romset-screen", "manifest-valid", "release-zip-contents")
SECONDS = 900


def last_lines(text: str, count: int = 12) -> str:
    """The end of what a start printed, on one line each, for a failure's message."""
    lines = [line.rstrip() for line in (text or "").splitlines() if line.strip()]
    return " | ".join(lines[-count:]) if lines else "nothing"


def check(out: Path, codes: dict[str, int | None], printed: dict[str, str] | None = None) -> int:
    """Merges OUT/<start>/selftest.json into OUT/selftest.json, copies the pictures up, prints each step, and returns 1
    when anything is wrong: a start that failed, or that reported no step (a start that could not open its window
    tested nothing), named with what it printed (`printed`, by start)."""
    bad: list[str] = []
    steps: list[dict] = []
    printed = printed or {}
    for name, code in codes.items():
        said = f"; it printed: {last_lines(printed[name])}" if name in printed else ""
        if code != 0:
            bad.append(f"the start `{name}` {'timed out' if code is None else f'exited {code}'}{said}")
        part = out / name
        try:
            mine = json.loads((part / "selftest.json").read_text(encoding="utf-8"))["steps"]
            if not mine:
                bad.append(f"the start `{name}` reported no step{said}")
            steps += mine
        except (OSError, ValueError, KeyError, TypeError) as e:
            bad.append(f"the start `{name}` left no good selftest.json: {e}{said}")
        for f in sorted(part.iterdir()) if part.is_dir() else ():
            if f.is_file() and f.name != "selftest.json" and f.suffix == ".png":
                # Copied, not moved: reading needs nothing of the folder's owner (a container's, on a Linux host).
                shutil.copyfile(f, out / f.name)
    (out / "selftest.json").write_text(json.dumps({"steps": steps}, indent=1, ensure_ascii=False), encoding="utf-8")
    names = [str(s.get("name")) for s in steps]
    for n in MUST:
        if n not in names:
            bad.append(f"step `{n}` was not reported")
    for n in sorted({n for n in names if names.count(n) > 1}):
        bad.append(f"step `{n}` was reported twice")
    for s in steps:
        ok = s.get("ok") is True
        shot = s.get("shot")
        if not ok:
            bad.append(f"step `{s.get('name')}` failed: {s.get('note', '')}")
        if shot:
            p = out / shot
            # A PNG's size is in its IHDR; a blank picture compresses to almost nothing.
            data = p.read_bytes() if p.is_file() else b""
            w, h = int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big")
            if len(data) < 8000 or w < 320 or h < 240:
                bad.append(f"step `{s.get('name')}`: {shot} is missing, small or blank ({w}x{h})")
        print(f"{'ok  ' if ok else 'BAD '} {s.get('name')}  {shot or ''}  {s.get('note', '')}")
    for b in bad:
        print(f"FAIL  {b}")
    failed = sum(s.get("ok") is not True for s in steps)
    print(f"{len(steps)} steps with no ROM set, {failed} failed; pictures in {out}")
    if not bad:
        print("PASS")
    return 1 if bad else 0


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    program, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    codes: dict[str, int | None] = {}
    printed: dict[str, str] = {}
    for name, group in STARTS:
        env = {**os.environ, "ROSEGARDEN_SELFTEST_GROUP": group}
        # What it prints is kept (and shown as it was) so that a start that fails or reports nothing is named with it.
        try:
            r = subprocess.run([str(program), "--data", str(out / f"data-{name}"), "--selftest", str(out / name)],
                               env=env, timeout=SECONDS, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, encoding="utf-8", errors="replace")
            codes[name], printed[name] = r.returncode, r.stdout or ""
        except subprocess.TimeoutExpired as e:
            said = e.output or ""
            codes[name], printed[name] = None, said.decode("utf-8", "replace") if isinstance(said, bytes) else said
        except OSError as e:
            codes[name], printed[name] = -1, f"it could not be started: {e}"
        print(f"--- the start `{name}` printed:\n{printed[name]}", flush=True)
    for name, _ in STARTS:
        shutil.rmtree(out / f"data-{name}", ignore_errors=True)
    return check(out, codes, printed)


if __name__ == "__main__":
    sys.exit(main())
