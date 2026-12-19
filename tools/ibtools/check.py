"""The comparison gate: every case in checks/*.toml, as JUnit. Gate machinery: locked, changed only by a person.

A case names a scenario and what to compare. The expected values are MAME's reference trace, never written by hand.
"""

from __future__ import annotations

import json
import os
import subprocess
import tempfile
import tomllib
from dataclasses import dataclass
from pathlib import Path
from xml.sax.saxutils import escape, quoteattr

from ibtools import build, oracle

KINDS = ("runner", "reference-repeats", "detects-corruption")
FIELDS = ("ram", "fb")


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
            unknown = set(item) - {"id", "kind", "scenario", "frames", "compare"}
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
            compare = tuple(item.get("compare", FIELDS))
            if not compare or any(c not in FIELDS for c in compare):
                raise CaseError(f"{path}: {cid}: compare takes {', '.join(FIELDS)}")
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
            if ref[frame][f] != got[frame][f]:
                return f"frame {frame}: {f} is {got[frame][f]}, the reference has {ref[frame][f]}"
    return None


def runner_trace(tree: Path, sc: oracle.Scenario, out: Path) -> str | None:
    """Run the built headless runner on the scenario. Returns an error text, or None with the trace in ``out``."""
    exe = build.runner_exe(tree)
    if not exe.is_file():
        return f"{exe.relative_to(tree)} was not built"
    inputs = out.with_suffix(".inputs")
    inputs.write_text(sc.flat(), encoding="utf-8")
    cmd = [str(exe), "--rom-dir", str(oracle.unpack_roms()), "--inputs", str(inputs),
           "--frames", str(sc.frames), "--trace", str(out)]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=300 + sc.frames,
                           env={**os.environ, "IBARA_CLOCK": oracle.clock_text()},
                           creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
    except subprocess.TimeoutExpired:
        return "the runner timed out"
    if r.returncode != 0:
        return f"the runner exited {r.returncode}: {(r.stderr or r.stdout).strip()[-300:]}"
    return None


def run_case(tree: Path, case: Case, tmp: Path) -> Result:
    sc = oracle.load_scenario(case.scenario)
    n = case.last - case.first + 1
    what = f"{n} frames ({case.first}-{case.last}), {'+'.join(case.compare)}"
    ref = read_trace(oracle.reference(sc))
    if case.kind == "runner":
        out = tmp / f"{case.id}.trace"
        error = runner_trace(tree, sc, out)
        if error is not None:
            return Result(case, False, error)
        try:
            diff = first_difference(ref, read_trace(out), case)
        except CaseError as e:
            return Result(case, False, str(e))
        return Result(case, diff is None, diff or f"matches the reference over {what}", n)
    if case.kind == "reference-repeats":
        again = tmp / f"{case.id}.trace"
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
    if any(c.kind == "runner" for c in cases):
        build.build(tree)  # a failed build leaves no runner: each runner case then fails with "was not built"
    results: list[Result] = []
    with tempfile.TemporaryDirectory(prefix="ibara-check-") as tmp:
        for case in cases:
            results.append(run_case(tree, case, Path(tmp)))
            r = results[-1]
            print(f"{'PASS' if r.ok else 'FAIL'}  {case.file}/{case.id}: {r.detail}")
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
