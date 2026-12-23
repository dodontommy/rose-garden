"""The recompiler's proof over every scenario (runner/recomp/README.md, "The proof").

uv run python runner/recomp/check_blocks.py [--only NAME ...] [--timing interpreter|cache] [--frames N]
                                           [--segment N] [--jobs N] [--out FILE] [--build] [--verbose] [--speed]
                                           [-- EXTRA ARGS FOR ibara-recomp-check]

Plays every scenario of the three games, in both CPU timings, through build/release/ibara-recomp-check, at most 8 at
once, each holding one of the machine's slots (tools/ibtools/slots.py: never more than half the cores, whoever else
runs checks), at low priority, and prints one line for each run and the totals. Exit 0 when no run found a
difference. A scenario is proven in pieces of --segment frames (default 3000; 0 for one piece), side by side: the
piece from frame A to B plays frames 1 to A-1 on the interpreter's loops alone (compared with the headless runner's
machine every frame) and proves every block run from A to B. Besides the scenarios, in each timing, the check's own
programs that write over translated code (`--written-over`, written_over.h) and the one that runs every instruction
form the translator makes machine code for (`--forms`, every_form.h); `--only written-over forms` runs those alone.

--frames: only the first N frames of each scenario (a quick look; the proof is all of them). --out: the runs' JSON
lines to FILE. --build: build first. --verbose: each run's whole report. --speed: no proof; each scenario's whole
play on the recompiler and on the interpreter, timed, one at a time.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from ibtools import build, home, oracle, slots

MAX_JOBS = 8
WRITTEN_OVER = "written-over"
FORMS = "forms"
OWN = (WRITTEN_OVER, FORMS)


def main() -> int:
    argv = sys.argv[1:]
    extra: list[str] = []
    if "--" in argv:
        extra = argv[argv.index("--") + 1:]
        argv = argv[:argv.index("--")]
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--timing", choices=["interpreter", "cache"])
    ap.add_argument("--frames", type=int)
    ap.add_argument("--segment", type=int, default=3000)
    ap.add_argument("--jobs", type=int, default=min(MAX_JOBS, slots.SLOTS))
    ap.add_argument("--out", type=Path)
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--speed", action="store_true")
    args = ap.parse_args(argv)
    jobs = max(1, min(args.jobs, MAX_JOBS))

    tree = home.tree()
    if args.build and not build.build(tree):
        print("build failed")
        return 2
    exe = tree / "build" / "release" / ("ibara-recomp-check.exe" if os.name == "nt" else "ibara-recomp-check")
    work = tree / "build" / "recomp-check"
    work.mkdir(parents=True, exist_ok=True)
    timings = [args.timing] if args.timing else ["interpreter", "cache"]
    runs = []
    for path in sorted((tree / "scenarios").glob("*.toml")):
        if args.only and path.stem not in args.only:
            continue
        sc = oracle.load_scenario(path)
        inputs = work / f"{path.stem}.inputs"
        inputs.write_text(sc.flat(), encoding="utf-8")
        frames = min(sc.frames, args.frames) if args.frames else sc.frames
        step = frames if args.speed or args.segment <= 0 else args.segment
        for timing in timings:
            for first in range(1, frames + 1, step):
                runs.append((path.stem, sc, inputs, first, min(frames, first + step - 1), timing))
    for own, own_frames in ((WRITTEN_OVER, 3), (FORMS, 8)):
        if not args.speed and (not args.only or own in args.only):
            # The programs run with no ROM set as well; with one, the board boots with any scenario's game.
            sc = oracle.load_scenario(sorted((tree / "scenarios").glob("*.toml"))[0])
            for timing in timings:
                runs.append((own, sc, None, 1, own_frames, timing))
    for game in sorted({r[1].game for r in runs}):
        oracle.unpack_roms(game)

    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)

    def play(run: tuple) -> dict:
        name, sc, inputs, first, last, timing = run
        cmd = [str(exe), "--rom-dir", str(oracle.unpack_roms(sc.game)), "--frames", str(last), "--game", sc.game,
               "--cpu-timing", timing, *extra]
        if name in OWN:
            cmd += ["--" + name]
        else:
            cmd += ["--inputs", str(inputs)]
            cmd += ["--speed"] if args.speed else ["--check-from", str(first)]
        with slots.slot():
            r = subprocess.run(cmd, capture_output=True, text=True, creationflags=low)
        found = next((ln[6:] for ln in r.stdout.splitlines() if ln.startswith("json: ")), None)
        result = json.loads(found) if found else {"difference": (r.stdout + r.stderr)[-2000:] or "no output"}
        result.update(scenario=name, first=first, last=last, exit=r.returncode)
        line = f"{name:16} {timing:11} frames {first:5}-{last:5}  "
        if args.speed and r.returncode == 0:
            line += (f"recompiler {last / result['seconds']:.1f} frames/s, interpreter "
                     f"{last / result['machine_seconds']:.1f} frames/s")
        elif r.returncode == 0 and name in OWN:
            line += f"no difference: {result['checked']} runs checked"
        elif r.returncode == 0:
            line += (f"no difference: {result['blocks']} blocks, {result['checked']} runs checked, "
                     f"{result['checker_epoch_moves']} epoch moves by the checker, {result['seconds']:.0f} s")
        else:
            line += f"DIFFERENCE (exit {r.returncode}): {result.get('difference', '')}"
        if args.verbose:
            line += "\n" + r.stdout + r.stderr
        print(line, flush=True)
        return result

    # The longest first, cache timing (the slower to prove) before the interpreter's.
    order = sorted(runs, key=lambda r: (r[5] != "cache", -(r[4] - r[3]), r[0], r[3]))
    with ThreadPoolExecutor(max_workers=1 if args.speed else jobs) as pool:
        results = list(pool.map(play, order))
    if args.out:
        args.out.write_text("".join(json.dumps(r) + "\n" for r in results), encoding="utf-8")
    bad = [r for r in results if r["exit"] != 0]
    print(f"{len(results) - len(bad)} of {len(results)} runs without a difference")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
