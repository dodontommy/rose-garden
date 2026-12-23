"""The comparison gate: every case in checks/*.toml, as JUnit. Gate machinery: locked, changed only by a person.

A case names a scenario and what to compare. The expected values are MAME's reference trace, never written by hand.

The runner plays each scenario once, however many cases read it, and scenarios run side by side (slots.py). A case
that passed is not run again until something it depends on changes: the runner's source, these tools, the compiler,
the case, its scenario, or MAME and the ROM set (``_case_key``). A failure is never remembered.
"""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
import tempfile
import tomllib
import wave
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from xml.sax.saxutils import escape, quoteattr

import numpy as np

from ibtools import build, home, oracle, slots

KINDS = ("runner", "reference-repeats", "detects-corruption")
FIELDS = ("ram", "fb")
COMPARE = (*FIELDS, "audio")
# Sound samples in one frame: the sample rate over the frame rate (6.4 MHz pixel clock, 407 x 262 pixels a frame).
SAMPLES_PER_FRAME = oracle.WAV_RATE * 407 * 262 / 6_400_000
SLACK = 800  # samples (three frames): how far the two recordings' starts may be apart
# The pace comparison (a case with `timing = "cache"`): the runner with its CPU cache-timing model against MAME's
# recompiler, which cannot be matched hash for hash (it checks for interrupts at block ends). Each picture is looked
# up by its hash in both traces; the frame it first shows at may differ by PACE_SLACK frames at most, and at
# least PACE_FOUND of the reference's distinct pictures must show at all.
TIMINGS = ("interpreter", "cache")
PACE_SLACK = 4
PACE_FOUND = 0.6


class CaseError(ValueError):
    pass


@dataclass(frozen=True)
class Case:
    file: str  # stem of the checks file
    id: str
    kind: str
    scenario: Path
    first: int
    last: int
    compare: tuple[str, ...]
    timing: str = "interpreter"

    @property
    def junit(self) -> tuple[str, str]:
        return f"checks.{self.file}", self.id


@dataclass(frozen=True)
class Result:
    case: Case
    ok: bool
    detail: str  # what was compared, or the first difference
    frames: int = 0


def load_cases(root: Path) -> list[Case]:
    cases: list[Case] = []
    seen: set[str] = set()
    for path in sorted((root / "checks").glob("*.toml")):
        try:
            data = tomllib.loads(path.read_text(encoding="utf-8"))
        except tomllib.TOMLDecodeError as e:
            raise CaseError(f"{path}: {e}") from e
        for item in data.get("case", []):
            unknown = set(item) - {"id", "kind", "scenario", "frames", "compare", "timing"}
            if unknown:
                raise CaseError(f"{path}: unknown key `{sorted(unknown)[0]}`")
            cid, kind = item.get("id"), item.get("kind", "runner")
            if not isinstance(cid, str) or not cid or cid in seen:
                raise CaseError(f"{path}: a case needs a unique `id`")
            seen.add(cid)
            if kind not in KINDS:
                raise CaseError(f"{path}: {cid}: kind must be one of {', '.join(KINDS)}")
            scenario = root / str(item.get("scenario"))
            sc = oracle.load_scenario(scenario)
            first, last = item.get("frames", [1, sc.frames])
            if not 1 <= first <= last <= sc.frames:
                raise CaseError(f"{path}: {cid}: frames must lie within 1..{sc.frames}")
            timing = item.get("timing", "interpreter")
            if timing not in TIMINGS:
                raise CaseError(f"{path}: {cid}: timing must be one of {', '.join(TIMINGS)}")
            if timing == "cache":
                if kind != "runner" or item.get("compare", ["pace"]) != ["pace"]:
                    raise CaseError(f'{path}: {cid}: a `timing = "cache"` case is a runner case comparing ["pace"]')
                cases.append(Case(path.stem, cid, kind, scenario, first, last, ("pace",), timing))
                continue
            compare = tuple(item.get("compare", FIELDS))
            if not compare or any(c not in COMPARE for c in compare):
                raise CaseError(f"{path}: {cid}: compare takes {', '.join(COMPARE)}")
            if "audio" in compare and kind != "runner":
                raise CaseError(f"{path}: {cid}: only a runner case compares audio")
            cases.append(Case(path.stem, cid, kind, scenario, first, last, compare))
    return cases


def read_trace(path: Path) -> dict[int, dict[str, str]]:
    """frame -> {ram, fb}. Raises CaseError for a trace that is malformed or cut short."""
    lines = path.read_text(encoding="utf-8").splitlines()
    if not lines or lines[0] != "# ibara-trace 1" or lines[-1] != "# end":
        raise CaseError(f"{path.name} is not a complete ibara-trace 1 file")
    frames: dict[int, dict[str, str]] = {}
    for line in lines:
        if line.startswith("F "):
            parts = line.split()
            if len(parts) != 4:
                raise CaseError(f"{path.name}: bad line `{line}`")
            frames[int(parts[1])] = {"ram": parts[2].lower(), "fb": parts[3].lower()}
    return frames


def first_difference(ref: dict[int, dict[str, str]], got: dict[int, dict[str, str]], case: Case) -> str | None:
    for frame in range(case.first, case.last + 1):
        if frame not in ref:
            raise CaseError(f"the reference has no frame {frame}")
        if frame not in got:
            return f"frame {frame}: missing from the trace under test"
        for f in case.compare:
            if f == "audio":
                continue
            if ref[frame][f] != got[frame][f]:
                return f"frame {frame}: {f} is {got[frame][f]}, the reference has {ref[frame][f]}"
    return None


def read_wav(path: Path) -> np.ndarray:
    try:
        with wave.open(str(path), "rb") as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (oracle.WAV_RATE, 1, 2):
                raise CaseError(f"{path.name} is not {oracle.WAV_RATE} Hz 16-bit mono")
            return np.frombuffer(w.readframes(w.getnframes()), dtype="<i2")
    except (wave.Error, EOFError, OSError) as e:
        raise CaseError(f"{path.name} is not a WAV file: {e}") from e


def audio_difference(ref: np.ndarray, got: np.ndarray, case: Case) -> str | None:
    """Sample-exact comparison over the case's frames. The two recordings may start a constant number of samples
    apart (MAME's file does not start at power-on); the offset that fits the first sound is found, then held."""
    lo = int((case.first - 1) * SAMPLES_PER_FRAME)
    hi = min(int(case.last * SAMPLES_PER_FRAME), len(ref) - SLACK)
    loud = np.flatnonzero(ref[lo:hi])
    if len(loud) == 0:
        raise CaseError("the reference is silent over these frames: nothing to compare")
    a = lo + int(loud[0])
    probe = ref[a:min(a + 16000, hi)]
    best, best_len = 0, -1
    for off in range(-SLACK, SLACK + 1):
        if a + off < 0 or a + off + len(probe) > len(got):
            continue
        bad = np.flatnonzero(got[a + off:a + off + len(probe)] != probe)
        n = int(bad[0]) if len(bad) else len(probe)
        if n > best_len:
            best, best_len = off, n
    if best_len < 0:
        return f"audio: the recording under test has {len(got)} samples, the reference {len(ref)}"
    g_lo, g_hi = lo + best, hi + best
    if g_lo < 0:
        lo, g_lo = lo - g_lo, 0
    if g_hi > len(got):
        return f"audio: the recording under test ends at sample {len(got)}, before frame {case.last}"
    bad = np.flatnonzero(got[g_lo:g_hi] != ref[lo:hi])
    if len(bad) == 0:
        return None
    i = lo + int(bad[0])
    return (f"audio: sample {i} (about frame {int(i / SAMPLES_PER_FRAME) + 1}) is {int(got[i + best])}, the reference "
            f"has {int(ref[i])}; {len(bad)} of {hi - lo} samples differ, with the recording under test taken "
            f"{best} samples later than the reference")


def pace_difference(ref: dict[int, dict[str, str]], got: dict[int, dict[str, str]], case: Case) -> str | None:
    """None when every picture both traces show first appears within PACE_SLACK frames of the reference's."""
    def firsts(t: dict[int, dict[str, str]]) -> dict[str, int]:
        seen: dict[str, int] = {}
        for frame in range(case.first, case.last + 1):
            if frame in t:
                seen.setdefault(t[frame]["fb"], frame)
        return seen
    for frame in (case.first, case.last):
        if frame not in ref:
            raise CaseError(f"the reference has no frame {frame}")
        if frame not in got:
            return f"frame {frame}: missing from the trace under test"
    a, b = firsts(ref), firsts(got)
    lags = sorted((frame, b[h] - frame) for h, frame in a.items() if h in b)
    if len(lags) < PACE_FOUND * len(a):
        return (f"pace: {len(lags)} of the reference's {len(a)} distinct pictures show in the trace under test; "
                f"at least {int(PACE_FOUND * 100)}% must")
    worst = max(lags, key=lambda x: abs(x[1]))
    if abs(worst[1]) > PACE_SLACK:
        first_bad = next(x for x in lags if abs(x[1]) > PACE_SLACK)
        return (f"pace: the picture MAME's recompiler first shows at frame {first_bad[0]} shows {abs(first_bad[1])} "
                f"frames {'earlier' if first_bad[1] < 0 else 'later'} in the trace under test (first beyond "
                f"{PACE_SLACK}); the furthest is {worst[1]:+d} at frame {worst[0]}; {len(lags)} pictures compared")
    return None


def runner_trace(tree: Path, sc: oracle.Scenario, out: Path, wav: Path | None = None,
                 timing: str = "interpreter") -> str | None:
    """Run the built headless runner on the scenario. Returns an error text, or None with the trace in ``out``."""
    exe = build.runner_exe(tree)
    if not exe.is_file():
        return f"{exe.relative_to(tree)} was not built"
    inputs = out.with_suffix(".inputs")
    inputs.write_text(sc.flat(), encoding="utf-8")
    cmd = [str(exe), "--rom-dir", str(oracle.unpack_roms(sc.game)), "--inputs", str(inputs),
           "--frames", str(sc.frames), "--trace", str(out)]
    if sc.game != "ibara":
        cmd += ["--game", sc.game]
    if wav is not None:
        cmd += ["--wav", str(wav)]
    if timing != "interpreter":
        cmd += ["--cpu-timing", timing]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=300 + sc.frames,
                           env={**os.environ, "IBARA_CLOCK": oracle.clock_text()},
                           creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
    except subprocess.TimeoutExpired:
        return "the runner timed out"
    if r.returncode != 0:
        return f"the runner exited {r.returncode}: {(r.stderr or r.stdout).strip()[-300:]}"
    return None


def _source_key(tree: Path) -> str:
    """Everything the runner and its comparison are made of, but the case itself."""
    h = hashlib.sha256()
    files = [tree / "CMakeLists.txt"]
    for d in ("runner", "tools/ibtools"):
        files += [p for p in (tree / d).rglob("*") if p.is_file() and "__pycache__" not in p.parts]
    for p in sorted(files):
        text = p.read_bytes().replace(b"\r\n", b"\n")  # a checkout's line endings are not a change
        h.update(f"{p.relative_to(tree).as_posix()}\0".encode() + hashlib.sha256(text).digest())
    env = {k.upper(): v for k, v in build.msvc_environment().items()}
    h.update(f"{env.get('VCTOOLSVERSION')} {env.get('WINDOWSSDKVERSION')}".encode())
    return h.hexdigest()


def _case_key(source: str, case: Case) -> str:
    sc = oracle.load_scenario(case.scenario)
    what = [source, oracle.reference_key(sc, case.timing == "cache"), case.kind, str(case.first), str(case.last),
            "+".join(case.compare), case.timing]
    return hashlib.sha256("\n".join(what).encode()).hexdigest()[:32]


# What one run of the runner needs: the scenario and the timing. Cases that share both share the run.
Play = tuple[Path, str]


def play_all(tree: Path, cases: list[Case], tmp: Path, pool: ThreadPoolExecutor) -> dict[Play, str | None]:
    """Make the references and run the runner once for each scenario the cases read, side by side. The runs' errors."""
    scenarios = {(c.scenario, c.timing): oracle.load_scenario(c.scenario) for c in cases}
    for game in sorted({sc.game for sc in scenarios.values()}):
        oracle.unpack_roms(game)
    sound = {(c.scenario, c.timing) for c in cases if "audio" in c.compare}
    played = {(c.scenario, c.timing) for c in cases if c.kind == "runner"}

    def reference(play: Play) -> None:
        with slots.slot():
            if play in sound:
                oracle.reference_wav(scenarios[play])  # writes the trace too
            oracle.reference(scenarios[play], drc=play[1] == "cache")

    def runner(play: Play) -> str | None:
        out = trace_path(tmp, play)
        with slots.slot():
            return runner_trace(tree, scenarios[play], out, out.with_suffix(".wav") if play in sound else None, play[1])

    list(pool.map(reference, scenarios))
    order = sorted(played, key=lambda p: -scenarios[p].frames)
    return dict(zip(order, pool.map(runner, order), strict=True))


def trace_path(tmp: Path, play: Play) -> Path:
    return tmp / f"{play[0].stem}-{play[1]}.trace"


def run_case(case: Case, tmp: Path, errors: dict[Play, str | None]) -> Result:
    sc = oracle.load_scenario(case.scenario)
    play = (case.scenario, case.timing)
    out, error = trace_path(tmp, play), errors.get(play)
    n = case.last - case.first + 1
    what = f"{n} frames ({case.first}-{case.last}), {'+'.join(case.compare)}"
    if case.timing == "cache":
        if error is not None:
            return Result(case, False, error)
        try:
            diff = pace_difference(read_trace(oracle.reference(sc, drc=True)), read_trace(out), case)
        except CaseError as e:
            return Result(case, False, str(e))
        return Result(case, diff is None, diff or f"keeps pace with MAME's recompiler over {n} frames "
                      f"({case.first}-{case.last}), within {PACE_SLACK} frames", n)
    ref = read_trace(oracle.reference(sc))
    if case.kind == "runner":
        wav = out.with_suffix(".wav") if "audio" in case.compare else None
        if error is not None:
            return Result(case, False, error)
        try:
            diff = first_difference(ref, read_trace(out), case)
            if diff is None and wav is not None:
                if not wav.is_file():
                    return Result(case, False, "the runner wrote no sound (--wav)")
                diff = audio_difference(read_wav(oracle.reference_wav(sc)), read_wav(wav), case)
        except CaseError as e:
            return Result(case, False, str(e))
        return Result(case, diff is None, diff or f"matches the reference over {what}", n)
    if case.kind == "reference-repeats":
        again = tmp / f"{case.id}-again.trace"
        with slots.slot():
            oracle.run_mame(sc, again)
        diff = first_difference(ref, read_trace(again), case)
        return Result(case, diff is None, diff or f"a second MAME run matches over {what}", n)
    # detects-corruption: the comparer must name the exact frame of a planted difference
    frame = (case.first + case.last) // 2
    bad = {k: dict(v) for k, v in ref.items()}
    field = case.compare[-1]
    bad[frame][field] = f"{int(bad[frame][field], 16) ^ 1:08x}"
    diff = first_difference(ref, bad, case)
    ok = diff is not None and diff.startswith(f"frame {frame}: {field} ")
    return Result(case, ok, f"a planted {field} difference at frame {frame} was reported as: {diff}", n)


def write_junit(path: Path, results: list[Result]) -> None:
    failures = sum(not r.ok for r in results)
    rows = []
    for r in results:
        cls, name = r.case.junit
        body = "" if r.ok else f"<failure message={quoteattr(r.detail[:300])}>{escape(r.detail)}</failure>"
        rows.append(f"  <testcase classname={quoteattr(cls)} name={quoteattr(name)}>{body}</testcase>")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        f'<?xml version="1.0" encoding="utf-8"?>\n<testsuite name="checks" tests="{len(results)}" '
        f'failures="{failures}" errors="0">\n' + "\n".join(rows) + "\n</testsuite>\n", encoding="utf-8")


def run(tree: Path, junit: Path | None, counterexample: Path | None, only: list[str]) -> int:
    cases = load_cases(tree)
    if counterexample is not None:  # a reviewer's scenario: the runner must match the reference over all of it
        sc = oracle.load_scenario(counterexample)
        cases = [Case("counterexample", counterexample.stem, "runner", counterexample, 1, sc.frames, FIELDS)]
    if only:
        names = {Path(o).name for o in only if Path(o).parent.name == "checks"}
        cases = [c for c in cases if f"{c.file}.toml" in names]
    source, kept = _source_key(tree), home.main_tree() / "corpus" / "passed"
    kept.mkdir(parents=True, exist_ok=True)
    keys = {c.id: kept / f"{_case_key(source, c)}.json" for c in cases}
    todo = [c for c in cases if not keys[c.id].is_file()]
    if any(c.kind == "runner" for c in todo):
        build.build(tree)  # a failed build leaves no runner: each runner case then fails with "was not built"
    new: dict[str, Result] = {}
    with tempfile.TemporaryDirectory(prefix="ibara-check-") as tmp, ThreadPoolExecutor(slots.SLOTS) as pool:
        errors = play_all(tree, todo, Path(tmp), pool)

        def judge(c: Case) -> Result:
            return run_case(c, Path(tmp), errors)

        for r in pool.map(judge, todo):
            new[r.case.id] = r
            if r.ok:
                keys[r.case.id].write_text(json.dumps({"detail": r.detail, "frames": r.frames}), encoding="utf-8")
    results: list[Result] = []
    for case in cases:
        if case.id in new:
            r, note = new[case.id], ""
        else:
            saved = json.loads(keys[case.id].read_text(encoding="utf-8"))
            r, note = Result(case, True, saved["detail"], saved["frames"]), " (nothing it depends on has changed)"
        results.append(r)
        print(f"{'PASS' if r.ok else 'FAIL'}  {case.file}/{case.id}: {r.detail}{note}")
    if junit is not None:
        write_junit(junit, results)
    evidence = tree / "local" / "evidence.json"
    evidence.parent.mkdir(exist_ok=True)
    evidence.write_text(json.dumps(
        [{"case": f"{r.case.file}/{r.case.id}", "kind": r.case.kind, "passed": r.ok, "frames": r.frames,
          "detail": r.detail} for r in results], indent=1), encoding="utf-8")
    passed = sum(r.ok for r in results)
    print(f"{passed} of {len(results)} cases passed")
    return 0 if passed == len(results) else 1
