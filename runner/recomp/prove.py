"""The games on the recompiler give the interpreter's own trace (runner/recomp/README.md, "In the machine").

uv run python runner/recomp/prove.py [--only NAME ...] [--timing interpreter|cache] [--frames N] [--jobs N]
                                     [--build] [--no-states] [--out FILE]
uv run python runner/recomp/prove.py --blit [--quick] [--build]
uv run python runner/recomp/prove.py --blit-speed [--only NAME ...] [--timing T] [--turns N] [--frames N] [--build]

--blit runs the blitter's proof instead (build/release/ibara-blit prove: its fast path, SSE2 or NEON, against its
plain loop over every channel value; runner/blit_tool.cpp), so that `uv run ibara mac prove --blit` proves NEON there.
--blit-speed times the whole machine with the old blitter and the new instead (blit_speed below; docs/notes/findings.md,
"A faster blitter").

Plays every scenario of `scenarios/` (the three games), in both CPU timings, through build/release/ibara-headless twice,
`--engine interpreter` and `--engine recomp`, side by side: at most 8 runs at once, each holding one of the machine's
slots (tools/ibtools/slots.py), at low priority. Each run writes its trace (work RAM's and the picture's CRC at every
frame) and its sound trace (the CRC of the samples the speaker got in every frame); the two runs' lines must be the
same, and the first frame that differs is named, with what differs there.

Then, unless --no-states, a state each engine saved halfway is played on to the end by the other engine (as a save
state or a replay made with one engine is played on with the other), and its lines must be the interpreter's own from
there on.

Each run also gives the machine's own time (run_frame alone, `--speed-out`) and its longest frame, printed for both
engines. Exit 0 when every pair is the same.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from ibtools import build, home, oracle, slots

MAX_JOBS = 8
ENGINES = ("interpreter", "recomp")


def read_lines(path: Path, tag: str) -> dict[int, tuple[str, ...]]:
    """`tag <frame> rest...` lines by frame."""
    out: dict[int, tuple[str, ...]] = {}
    if not path.exists():
        return out
    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0] == tag:
            out[int(parts[1])] = tuple(parts[2:])
    return out


def first_difference(a: Path, b: Path, sa: Path, sb: Path, first: int, last: int, sound_count: bool) -> str | None:
    """The first frame in first..last whose trace or sound line differs between two runs, and what differs; None when
    they are the same. `sound_count` false: only each frame's own samples' CRC is compared (a run from a state counts
    its samples from the load)."""
    ta, tb = read_lines(a, "F"), read_lines(b, "F")
    xa, xb = read_lines(sa, "S"), read_lines(sb, "S")
    for f in range(first, last + 1):
        what = []
        la, lb = ta.get(f), tb.get(f)
        if la is None or lb is None:
            return f"frame {f}: {'the first' if la is None else 'the second'} run has no trace line"
        if la[0] != lb[0]:
            what.append(f"work RAM ({la[0]} against {lb[0]})")
        if la[1] != lb[1]:
            what.append(f"picture ({la[1]} against {lb[1]})")
        oa, ob = xa.get(f), xb.get(f)
        if oa is None or ob is None:
            return f"frame {f}: {'the first' if oa is None else 'the second'} run has no sound line"
        if (sound_count and oa[0] != ob[0]) or oa[1] != ob[1]:
            what.append(f"sound ({' '.join(oa)} against {' '.join(ob)})")
        if what:
            return f"frame {f}: " + ", ".join(what)
    return None


BOOT = 600  # the frames a game takes to boot (it loads from NAND): not play
FRAME_MS = 1000 / 60.024  # the board's frame


def speed(path: Path) -> dict:
    head, times = path.read_text(encoding="utf-8").splitlines()[:2]
    p = head.split()
    d = dict(zip(p[0::2], p[1::2]))
    us = [int(t) for t in times.split()[1:]]
    play = us[BOOT:]
    worst = max(range(len(play)), key=play.__getitem__) if play else -1
    return {"frames": int(d["frames"]), "seconds": float(d["seconds"]), "longest_ms": float(d["longest_ms"]),
            "longest_at": int(d["at"]), "play_longest_ms": play[worst] / 1000 if play else 0.0,
            "play_longest_at": BOOT + worst + 1 if play else 0,
            "play_late": sum(1 for t in play if t / 1000 > FRAME_MS)}


def fl(s: dict) -> str:
    """The longest frames: of all, and of those after boot (with how many took longer than the board's frame)."""
    text = f"longest {s['longest_ms']:.1f} ms (frame {s['longest_at']})"
    if s["play_longest_at"]:
        text += (f", after boot {s['play_longest_ms']:.1f} ms (frame {s['play_longest_at']}, "
                 f"{s['play_late']} over {FRAME_MS:.1f} ms)")
    return text


LONG_PLAYS = ("long-play", "blk-long-play", "pink-long-play")


def load() -> str:
    """The system's load average over the last minute, where it says one (not Windows)."""
    return f"{os.getloadavg()[0]:.2f}" if hasattr(os, "getloadavg") else "n/a"


def blit_speed(tree: Path, exe: Path, args) -> int:
    """--blit-speed: each long play (or --only's), cache timing (or --timing's), on both engines, with the old blitter
    (`--blit plain`: MAME's loop and the old screen copy) and the new, one run at a time, `--turns` turns with the order
    swapped each turn. Prints the machine's frames a second (run_frame alone) and its longest frames for each run, and
    checks that the two blitters' traces are the same. Exit 1 when one differs or a run fails."""
    work = tree / "build" / "blit-speed"
    work.mkdir(parents=True, exist_ok=True)
    env = {**os.environ, "IBARA_CLOCK": oracle.clock_text()}
    timing = args.timing or "cache"
    names = args.only or list(LONG_PLAYS)
    print(f"{os.cpu_count()} processors; load average {load()} at the start", flush=True)
    bad = 0
    for name in names:
        sc = oracle.load_scenario(tree / "scenarios" / f"{name}.toml")
        inputs = work / f"{name}.inputs"
        inputs.write_text(sc.flat(), encoding="utf-8")
        frames = min(sc.frames, args.frames) if args.frames else sc.frames
        roms = oracle.unpack_roms(sc.game)
        for engine in ENGINES:
            for turn in range(max(1, args.turns)):
                order = ("plain", "fast") if turn % 2 == 0 else ("fast", "plain")
                got: dict[str, dict] = {}
                for blit in order:
                    base = work / f"{name}-{timing}-{engine}-{blit}-{turn + 1}"
                    trace, spd = base.with_suffix(".trace"), base.with_suffix(".speed")
                    cmd = [str(exe), "--rom-dir", str(roms), "--game", sc.game, "--inputs", str(inputs),
                           "--frames", str(frames), "--trace", str(trace), "--speed-out", str(spd),
                           "--cpu-timing", timing, "--engine", engine, "--blit", blit]
                    before = load()
                    with slots.slot():
                        r = subprocess.run(cmd, capture_output=True, text=True, env=env)
                    if r.returncode != 0:
                        print(f"{name} {engine} {blit}: exit {r.returncode}: {(r.stdout + r.stderr)[-400:]}")
                        bad += 1
                        continue
                    got[blit] = {**speed(spd), "trace": trace, "load": f"{before} to {load()}"}
                if len(got) < 2:
                    continue
                same = got["plain"]["trace"].read_bytes() == got["fast"]["trace"].read_bytes()
                bad += not same
                p, f = got["plain"], got["fast"]
                fps_p, fps_f = p["frames"] / p["seconds"], f["frames"] / f["seconds"]
                print(f"{name:15} {engine:11} turn {turn + 1} ({order[0]} first): old {fps_p:.0f} frames/s, "
                      f"{fl(p)}, load {p['load']}; new {fps_f:.0f} frames/s, {fl(f)}, load {f['load']}; "
                      f"{fps_f / fps_p:.2f}x; traces {'the same' if same else 'DIFFER'}", flush=True)
    return 1 if bad else 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--timing", choices=["interpreter", "cache"])
    ap.add_argument("--frames", type=int)
    ap.add_argument("--jobs", type=int, default=min(MAX_JOBS, slots.SLOTS))
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--no-states", action="store_true")
    ap.add_argument("--out", type=Path)
    ap.add_argument("--blit", action="store_true", help="instead: the blitter's fast path against its plain loop")
    ap.add_argument("--quick", action="store_true", help="with --blit: every 5th alpha and tint value, fewer draws")
    ap.add_argument("--blit-speed", action="store_true",
                    help="instead: the whole machine's frames a second, the old blitter (--blit plain) and the new")
    ap.add_argument("--turns", type=int, default=2, help="with --blit-speed: turns, the order swapped each turn")
    args = ap.parse_args()
    jobs = max(1, min(args.jobs, MAX_JOBS))

    tree = home.tree()
    if args.build and not build.build(tree):
        print("build failed")
        return 2
    if args.blit:
        # ibara-blit prove (runner/blit_tool.cpp), so `uv run ibara mac prove --blit` proves the NEON path on the Mac.
        blit = tree / "build" / "release" / ("ibara-blit.exe" if os.name == "nt" else "ibara-blit")
        return subprocess.run([str(blit), "prove", *(["--quick"] if args.quick else [])]).returncode
    exe = tree / "build" / "release" / ("ibara-headless.exe" if os.name == "nt" else "ibara-headless")
    if args.blit_speed:
        return blit_speed(tree, exe, args)
    work = tree / "build" / "recomp-prove"
    work.mkdir(parents=True, exist_ok=True)
    timings = [args.timing] if args.timing else ["interpreter", "cache"]
    cases = []
    for path in sorted((tree / "scenarios").glob("*.toml")):
        if args.only and path.stem not in args.only:
            continue
        sc = oracle.load_scenario(path)
        inputs = work / f"{path.stem}.inputs"
        inputs.write_text(sc.flat(), encoding="utf-8")
        frames = min(sc.frames, args.frames) if args.frames else sc.frames
        for timing in timings:
            cases.append((path.stem, sc, inputs, frames, timing))
    for game in sorted({c[1].game for c in cases}):
        oracle.unpack_roms(game)

    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    env = {**os.environ, "IBARA_CLOCK": oracle.clock_text()}

    def run(name: str, sc, inputs: Path, frames: int, timing: str, engine: str, tag: str,
            extra: list[str]) -> tuple[int, str, Path, Path, Path]:
        base = work / f"{name}-{timing}-{tag}"
        trace, sound, spd = base.with_suffix(".trace"), base.with_suffix(".sound"), base.with_suffix(".speed")
        cmd = [str(exe), "--rom-dir", str(oracle.unpack_roms(sc.game)), "--game", sc.game, "--inputs", str(inputs),
               "--frames", str(frames), "--trace", str(trace), "--sound-trace", str(sound), "--speed-out", str(spd),
               "--cpu-timing", timing, "--engine", engine, *extra]
        with slots.slot():
            r = subprocess.run(cmd, capture_output=True, text=True, creationflags=low, env=env)
        return r.returncode, (r.stdout + r.stderr)[-800:], trace, sound, spd

    def prove(case: tuple) -> dict:
        name, sc, inputs, frames, timing = case
        mid = frames // 2
        result: dict = {"scenario": name, "timing": timing, "frames": frames}
        states = {e: work / f"{name}-{timing}-{e}.state" for e in ENGINES}
        started = time.monotonic()
        with ThreadPoolExecutor(max_workers=2) as pair:
            futures = {e: pair.submit(run, name, sc, inputs, frames, timing, e, e,
                                      [] if args.no_states or mid < 1 else ["--state-out", str(mid), str(states[e])])
                       for e in ENGINES}
            runs = {e: f.result() for e, f in futures.items()}
        bad = [f"{e} exit {r[0]}: {r[1]}" for e, r in runs.items() if r[0] != 0]
        if bad:
            result["difference"] = "; ".join(bad)
        else:
            for e in ENGINES:
                result[e] = speed(runs[e][4])
            a, b = runs["interpreter"], runs["recomp"]
            diff = first_difference(a[2], b[2], a[3], b[3], 1, frames, True)
            if diff:
                result["difference"] = diff
            elif not args.no_states and mid >= 1:
                # Each engine plays on from the state the other saved.
                with ThreadPoolExecutor(max_workers=2) as pair:
                    other = {"interpreter": "recomp", "recomp": "interpreter"}
                    futures = {e: pair.submit(run, name, sc, inputs, frames, timing, e, f"{e}-from-{other[e]}",
                                              ["--state-in", str(states[other[e]])]) for e in ENGINES}
                    crossed = {e: f.result() for e, f in futures.items()}
                for e, r in crossed.items():
                    if r[0] != 0:
                        result["difference"] = f"{e} from the other's state: exit {r[0]}: {r[1]}"
                        break
                    d = first_difference(a[2], r[2], a[3], r[3], mid + 1, frames, False)
                    if d:
                        result["difference"] = f"{e} from the other's state at frame {mid}: {d}"
                        break
                result["states"] = "difference" not in result
        result["seconds"] = time.monotonic() - started
        line = f"{name:16} {timing:11} {frames:6} frames  "
        if "difference" in result:
            line += f"DIFFERENCE: {result['difference']}"
        else:
            i, r = result["interpreter"], result["recomp"]
            line += (f"the same{' (and from each other' + chr(39) + 's state)' if result.get('states') else ''}; "
                     f"interpreter {i['frames'] / i['seconds']:.0f} frames/s, {fl(i)}; "
                     f"recompiler {r['frames'] / r['seconds']:.0f} frames/s, {fl(r)}")
        print(line, flush=True)
        return result

    # The longest first.
    order = sorted(cases, key=lambda c: (-c[3], c[4] != "cache", c[0]))
    with ThreadPoolExecutor(max_workers=max(1, jobs // 2)) as pool:
        results = list(pool.map(prove, order))
    if args.out:
        args.out.write_text("".join(json.dumps(r) + "\n" for r in results), encoding="utf-8")
    bad = [r for r in results if "difference" in r]
    print(f"{len(results) - len(bad)} of {len(results)} scenario runs the same on both engines")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
