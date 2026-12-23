"""The recompiler's own programs under its proof, as the CI workflow runs them on each system after the build.

    python packaging/recomp_check.py PROGRAM [--arch ARCH ...]

PROGRAM is the build's ibara-recomp-check. Its programs are made up (runner/recomp/written_over.h, every_form.h: no
ROM bytes, and no ROM set is read), so they run on GitHub's machines: the recompiler's machine code made and proven
against the interpreter, block by block, on each host at every push. Four runs: `--written-over` (the programs that
write over translated code; one frame each: the cache timing's proof of their default three took 4 minutes on the
worker's PC, of one 28 s) and `--forms`
(every instruction form the translator makes machine code for, with varied operands), each in the interpreter's
timing and the cache timing.

--arch ARCH (macOS): each run through `arch -ARCH`, once per ARCH, and the host the program says it ran on must be
that one: `--arch arm64 --arch x86_64` runs the universal program natively on Apple Silicon (MAP_JIT) and its x86_64
half through Rosetta 2, which is skipped, and said so, where Rosetta 2 is not there.
Exits 1 when a run finds a difference, ends badly or runs on another host than asked. Python's standard library
alone.
"""

from __future__ import annotations

import subprocess
import sys
import time
from pathlib import Path

RUNS = (("--written-over", "--frames", "1"), ("--forms",))
TIMINGS = ("interpreter", "cache")
SECONDS = 1800
# What `arch` calls an architecture, and what ibara-recomp-check says of its host (check_main.cpp, `host:`).
HOSTS = {"arm64": "arm64", "x86_64": "x86-64"}


def rosetta() -> bool:
    """Whether this Mac runs x86_64 programs (Rosetta 2 on Apple Silicon, or an Intel Mac)."""
    try:
        return subprocess.run(["arch", "-x86_64", "/usr/bin/true"], capture_output=True, timeout=60).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def run(cmd: list[str], host: str | None) -> str | None:
    """One run, its output shown as it was; None when all is well, else what went wrong."""
    print("$ " + " ".join(cmd), flush=True)
    start = time.monotonic()
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=SECONDS)
    except subprocess.TimeoutExpired:
        return f"`{' '.join(cmd)}` did not end in {SECONDS} s"
    except OSError as e:
        return f"`{' '.join(cmd)}` could not be started: {e}"
    print(r.stdout + r.stderr, flush=True)
    print(f"exit {r.returncode} in {time.monotonic() - start:.0f} s", flush=True)
    said = {k: v for k, _, v in (ln.partition(": ") for ln in r.stdout.splitlines())}
    if r.returncode != 0 or said.get("result") != "no difference":
        return f"`{' '.join(cmd)}` exited {r.returncode}: {said.get('result') or (r.stdout + r.stderr)[-600:]}"
    if host and said.get("host") != host:
        return f"`{' '.join(cmd)}` ran on {said.get('host')!r}, not {host}"
    return None


def main() -> int:
    args = sys.argv[1:]
    if not args or args[0].startswith("-"):
        print(__doc__)
        return 2
    program, rest = str(Path(args[0]).resolve()), args[1:]  # (Windows starts no relative path with `/` in it)
    archs: list[str] = []
    while rest:
        if rest[0] == "--arch" and len(rest) > 1 and rest[1] in HOSTS:
            archs.append(rest[1])
            rest = rest[2:]
        else:
            print(f"unknown argument {rest[0]!r}\n{__doc__}")
            return 2
    prefixes: list[tuple[list[str], str | None]] = []
    skipped: list[str] = []
    for arch in archs:
        if arch == "x86_64" and not rosetta():
            skipped.append("x86_64: Rosetta 2 is not there, so the Intel half was not run")
            continue
        prefixes.append((["arch", f"-{arch}"], HOSTS[arch]))
    if not archs:
        prefixes.append(([], None))
    bad: list[str] = []
    done = 0
    for prefix, host in prefixes:
        for flags in RUNS:
            for timing in TIMINGS:
                if (e := run([*prefix, program, *flags, "--cpu-timing", timing], host)) is not None:
                    bad.append(e)
                done += 1
    for s in skipped:
        print(f"SKIPPED  {s}")
    for b in bad:
        print(f"FAIL  {b}")
    print(f"{done - len(bad)} of {done} runs of the recompiler's proof without a difference")
    if done == 0:
        print("FAIL  nothing was run")
        return 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
