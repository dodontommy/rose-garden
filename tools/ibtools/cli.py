"""The `ibara` command. Gate machinery: locked, changed only by a person."""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

from ibtools import build, check, home, mac, oracle, smoke

MAX_BYTES = 400_000  # nothing this repository should hold is larger; ROMs and generated code are
FONT_BYTES = 12_000_000  # a Japanese font under app/assets/fonts, with its licence beside it
DATA_SUFFIXES = {".bin", ".zip", ".chd", ".rom", ".trace", ".inp", ".sta", ".nv", ".7z"}


def _git(tree: Path, *args: str) -> str:
    return subprocess.run(["git", *args], cwd=tree, capture_output=True, text=True, encoding="utf-8",
                          errors="replace").stdout


def nodata(tree: Path) -> int:
    """No game data, traces or generated code among the files git would take."""
    bad = []
    for name in _git(tree, "ls-files", "-co", "--exclude-standard", "-z").split("\0"):
        p = tree / name
        if not name or not p.is_file():
            continue
        font = name.startswith("app/assets/fonts/") and p.suffix.lower() in (".ttf", ".otf")
        limit = FONT_BYTES if font else MAX_BYTES
        if p.suffix.lower() in DATA_SUFFIXES or p.stat().st_size > limit or name.startswith(("gen/", "corpus/")):
            bad.append(name)
    for name in bad:
        print(f"not allowed in the repository: {name}")
    return 1 if bad else 0


def mame_source(tree: Path, path: str) -> int:
    """One file of MAME at the reference's version, kept outside git. Refuses a file that is not BSD-3-Clause."""
    if ".." in path or not path.startswith(("src/", "3rdparty/")):
        print("give a path inside MAME's tree, such as src/mame/cave/cv1k.cpp", file=sys.stderr)
        return 1
    r = subprocess.run(["gh", "api", f"repos/mamedev/mame/contents/{path}?ref=mame0289",
                        "-H", "Accept: application/vnd.github.raw"], capture_output=True)
    if r.returncode != 0:
        print(f"could not fetch {path}: {r.stderr.decode(errors='replace').strip()[-200:]}", file=sys.stderr)
        return 1
    if b"license:BSD-3-Clause" not in r.stdout[:400]:
        print(f"{path} is not marked license:BSD-3-Clause: read it on GitHub if you must, but adapt nothing from it",
              file=sys.stderr)
        return 1
    out = tree / "local" / "mame" / path
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(r.stdout)
    print(out)
    return 0


def review_context(tree: Path) -> int:
    """The reviewer's whole input: the task's diff against the integration branch, and the gate's evidence."""
    base = _git(tree, "merge-base", "HEAD", "integration").strip() or _git(tree, "merge-base", "HEAD", "main").strip()
    print("## Diff of the task\n")
    print(_git(tree, "diff", base, "--", "."))
    for name in _git(tree, "ls-files", "-o", "--exclude-standard", "-z").split("\0"):
        if name and (tree / name).is_file():
            print(f"\n## New file {name}\n")
            print((tree / name).read_text(encoding="utf-8", errors="replace")[:60_000])
    shots = sorted((tree / "local" / "selftest").glob("*.png"))
    if shots:
        print("\n## Pictures the program's self-test took (read them: they are what the player sees)\n")
        print("\n".join(str(x) for x in shots))
        print((tree / "local" / "selftest" / "selftest.json").read_text(encoding="utf-8", errors="replace"))
    evidence = tree / "local" / "evidence.json"
    print("\n## Evidence of the last gate run (case, frames compared, result)\n")
    print(evidence.read_text(encoding="utf-8") if evidence.is_file() else "none recorded")
    return 0


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")  # type: ignore[union-attr]
    p = argparse.ArgumentParser(prog="ibara")
    sub = p.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check", help="run the comparison cases")
    c.add_argument("--junit", type=Path)
    c.add_argument("--counterexample", type=Path)
    c.add_argument("files", nargs="*", help="only the cases of these checks files")
    o = sub.add_parser("reference", help="make (or find) the reference trace of a scenario")
    o.add_argument("scenario", type=Path)
    s = sub.add_parser("snap", help="PNGs of the reference at the given frames")
    s.add_argument("scenario", type=Path)
    s.add_argument("out", type=Path)
    s.add_argument("frames", type=int, nargs="+")
    t = sub.add_parser("cputrace", help="the reference's executed instructions and registers over a frame range")
    t.add_argument("scenario", type=Path)
    t.add_argument("first", type=int)
    t.add_argument("last", type=int)
    t.add_argument("out", type=Path)
    ms = sub.add_parser("mame-source", help="fetch a BSD-3-Clause file of MAME 0.289 into local/mame")
    ms.add_argument("path", help="for example src/mame/cave/cv1k_v.cpp")
    sub.add_parser("build", help="build the C++ tree")
    sm = sub.add_parser("smoke", help="build the program and run its hidden self-test")
    sm.add_argument("--only", nargs="+", metavar="GROUP",
                    help="only these groups of app/selftest-groups.txt and what they need: a quick look, not the gate")
    mc = sub.add_parser("mac", help="run a check of this tree on the Mac (ibtools/mac.py)")
    mc.add_argument("--or-here", action="store_true", help="when the Mac is away, run it on this PC instead")
    mc.add_argument("--only-there", action="store_true", help="the self-test on the Mac alone, nothing built or run on "
                    "this PC (foreman's gaming mode); no room there: infra. A merge still runs it here in full")
    mc.add_argument("what", choices=sorted(mac.COMMANDS))
    mc.add_argument("args", nargs=argparse.REMAINDER, help="the check's own arguments")
    sub.add_parser("nodata", help="refuse game data in the repository")
    sub.add_parser("review-context", help="print the reviewer's input")
    a = p.parse_args(argv)
    try:
        tree = home.tree()
        if a.cmd == "check":
            return check.run(tree, a.junit, a.counterexample, a.files)
        if a.cmd == "reference":
            print(oracle.reference(oracle.load_scenario(a.scenario)))
            return 0
        if a.cmd == "snap":
            a.out.mkdir(parents=True, exist_ok=True)
            sc = oracle.load_scenario(a.scenario)
            snaps = {f: (a.out / f"reference-{f:06d}.png").resolve() for f in a.frames}
            oracle.run_mame(sc, a.out / "snap.trace", snaps)
            print("\n".join(str(v) for v in snaps.values()))
            return 0
        if a.cmd == "cputrace":
            sc = oracle.load_scenario(a.scenario)
            if not 1 <= a.first <= a.last <= sc.frames or a.last - a.first > 20:
                raise oracle.ScenarioError("cputrace takes at most 21 frames inside the scenario (about 90 MB each)")
            oracle.run_mame(sc, a.out, cpu=(a.first, a.last, a.out))
            print(a.out)
            return 0
        if a.cmd == "mame-source":
            return mame_source(tree, a.path)
        if a.cmd == "build":
            return 0 if build.build(tree) else 1
        if a.cmd == "smoke":
            return smoke.run(tree, a.only)
        if a.cmd == "mac":
            try:
                if a.only_there:
                    mac.must_take(tree)
                    return mac.run(tree, a.what, a.args)
                if a.or_here and a.what == "smoke" and os.name == "nt":
                    return mac.shared_smoke(tree, a.args)
                return mac.run(tree, a.what, a.args)
            except home.InfraError as e:
                if not a.or_here or a.what not in ("smoke", "check"):
                    raise
                print(f"{e}\nrunning it on this PC", flush=True)
                return main([a.what, *a.args])
        if a.cmd == "nodata":
            return nodata(tree)
        if os.environ.get("FOREMAN_WORKTREE"):
            tree = Path(os.environ["FOREMAN_WORKTREE"])
        return review_context(tree)
    except home.InfraError as e:
        print(f"infra: {e}", file=sys.stderr)
        return home.INFRA
    except (check.CaseError, oracle.ScenarioError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
