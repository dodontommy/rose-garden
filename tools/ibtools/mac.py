"""Runs this tree's checks on the owner's Mac, over ssh: a second machine for the long ones, and the only one that runs
the Mac program with real ROM sets. Gate machinery: locked, changed only by a person.

    uv run ibara mac smoke [--only GROUP...]     the self-test, on the Mac program; pictures to local/selftest-mac/
    uv run ibara mac check [FILES...]            the comparison with MAME's (this PC's) reference traces
    uv run ibara mac prove [ARGS...]             runner/recomp/prove.py: the recompiler against the interpreter
    uv run ibara mac blocks [ARGS...]            runner/recomp/check_blocks.py: the same, block by block

ibara.local.toml names it (`mac = "user@address"`; not committed). The files git would take are copied as they are
now, committed or not, into a tree of this worktree's own there, so its builds are incremental and any number of
worktrees may use the Mac at once; ibtools' slots over there share it out. The Mac holds the owner's ROM sets and a
copy of the reference traces made here (it has no MAME). Nothing of the game comes back but the self-test's pictures.

With `--or-here` the check goes where there is room: to this PC when the Mac is away, too busy (ROOM) or the tree old
(PASSES_SINCE). The Windows program is built here at the same time, so what only MSVC refuses is still found at once.

Exit codes are the command's own; 3 when there is no Mac or it does not answer: run the check here instead.
"""

from __future__ import annotations

import hashlib
import io
import re
import shlex
import shutil
import subprocess
import tarfile
import tomllib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from ibtools import build, home

BASE = "rose-garden"  # in the Mac's home folder: main/ (config, corpus, slots) and checked/<worktree>/
COPIES = "checked"  # was trees/, which older worktrees' tools empty down to five: one was taken away under a gate
TREES = 14  # the worktrees' copies kept there, the last used
PASSES_SINCE = "3175a45f8053f48f168d9011869a845c5869cf35"
ROOM = 5  # a worker's session there takes one, a gate's self-test two: beside four sessions one took 40 minutes
SSH = ("-o", "BatchMode=yes", "-o", "ConnectTimeout=8", "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=4")
COMMANDS = {
    "smoke": ["ibara", "smoke"],
    "check": ["ibara", "check"],
    "prove": ["python", "runner/recomp/prove.py", "--build"],
    "blocks": ["python", "runner/recomp/check_blocks.py"],
}
PATHS = "export PATH=/opt/homebrew/bin:/usr/local/bin:$PATH"


def _host() -> str:
    path = home.main_tree() / "ibara.local.toml"
    host = tomllib.loads(path.read_text(encoding="utf-8")).get("mac") if path.is_file() else None
    if not isinstance(host, str) or not re.fullmatch(r"[\w.-]+@[\w.-]+", host):
        raise home.InfraError("ibara.local.toml names no Mac (mac = \"user@address\"): run the check here")
    return host


def _ssh(host: str, script: str, data: bytes | None = None) -> subprocess.CompletedProcess[bytes]:
    r = subprocess.run(["ssh", *SSH, host, f"{PATHS}; {script}"], input=data if data is not None else b"",
                       capture_output=True)
    if r.returncode == 255:
        said = r.stderr.decode(errors="replace")[-200:]
        raise home.InfraError(f"the Mac does not answer: run the check here ({said})")
    return r


def _tar(root: Path, names: list[str]) -> bytes:
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w") as t:
        for n in names:
            t.add(root / n, n, recursive=False)
    return out.getvalue()


def _files(tree: Path) -> list[str]:
    r = subprocess.run(["git", "ls-files", "-co", "--exclude-standard", "-z"], cwd=tree, capture_output=True)
    names = r.stdout.decode("utf-8").split("\0")
    return sorted(n for n in names if n and (tree / n).is_file())


# Takes away files the tree no longer has (never build/, local/ or .venv/), then unpacks the archive, leaving alone any
# file whose bytes are the same, so that only what changed is built again.
UNPACK = r"""
import io, os, sys, tarfile
from pathlib import Path
root = Path(sys.argv[1]).expanduser(); root.mkdir(parents=True, exist_ok=True)
t = tarfile.open(fileobj=io.BytesIO(sys.stdin.buffer.read()))
members = {m.name: m for m in t.getmembers()}
for d, dirs, files in os.walk(root):
    if Path(d) == root: dirs[:] = [x for x in dirs if x not in ("build", "local", ".venv", ".git")]
    dirs[:] = [x for x in dirs if x != "__pycache__"]
    for f in files:
        if (Path(d) / f).relative_to(root).as_posix() not in members: (Path(d) / f).unlink()
changed = 0
for n, m in members.items():
    p, new = root / n, t.extractfile(m).read()
    if p.is_file() and p.read_bytes() == new: continue
    p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(new); changed += 1
os.utime(root)
print(changed)
"""


def _send(host: str, tree: Path, there: str) -> str:
    r = _ssh(host, f"/usr/bin/python3 -c {shlex.quote(UNPACK)} {shlex.quote(there)}", _tar(tree, _files(tree)))
    if r.returncode != 0:
        raise home.InfraError(f"the tree could not be copied to the Mac: {r.stderr.decode(errors='replace')[-300:]}")
    return r.stdout.decode().strip()


def fits(tree: Path) -> bool:
    """Whether the tree has the commit since which the whole self-test passes on a Mac: an older one fails there. So
    does one with the practice screen but not the exec-memory task's correction (two boards on a thread: SIGBUS),
    and one whose light-frame step still counts the Mac's renderer's own allocations as the program's."""
    memory = tree / "runner" / "recomp" / "exec_memory.cpp"
    practice = (tree / "app" / "src" / "app_practice.cpp").is_file()
    if practice and "if (!kMapJit) protect" not in memory.read_text("utf-8"):
        return False
    light = tree / "app" / "src" / "selftest_light_frame.cpp"
    if light.is_file() and "kRendererAllocs" not in light.read_text("utf-8"):
        return False
    return subprocess.run(["git", "merge-base", "--is-ancestor", PASSES_SINCE, "HEAD"], cwd=tree,
                          capture_output=True).returncode == 0


def has_room(alone: bool = False) -> bool:
    """`alone`: room only while no other self-test runs there. Two at once took over 40 minutes, a gate's limit."""
    r = _ssh(_host(), "pgrep -f '^caffeinate -i nice -n 5 uv run ibara smoke' | wc -l; pgrep -x claude | wc -l")
    if r.returncode != 0:
        return False
    tests, workers = (int(n) for n in r.stdout.split())
    return workers + 2 * tests + 2 <= ROOM and not (alone and tests)


def _send_references(host: str) -> None:
    here = {p.name: p for p in home.cache_dir().iterdir() if p.suffix in (".trace", ".wav")}
    r = _ssh(host, f"mkdir -p {BASE}/main/corpus/traces && ls {BASE}/main/corpus/traces")
    new = sorted(set(here) - set(r.stdout.decode().split()))
    if new:
        _ssh(host, f"tar -C {BASE}/main/corpus/traces -xf -", _tar(home.cache_dir(), new))


def run(tree: Path, command: str, args: list[str]) -> int:
    host = _host()
    name = f"{re.sub(r'[^A-Za-z0-9-]', '-', tree.name)}-{hashlib.sha256(str(tree).lower().encode()).hexdigest()[:8]}"
    there = f"{BASE}/{COPIES}/{name}"
    changed = _send(host, tree, f"~/{there}")
    if command == "check":
        _send_references(host)
    # The oldest copies go; one in use was touched just now.
    _ssh(host, f"cd {BASE}/{COPIES} && ls -t | tail -n +{TREES + 1} | while read -r d; do rm -rf \"./$d\"; done")
    print(f"on the Mac ({changed} files changed there):", flush=True)
    line = " ".join(["uv", "run", *COMMANDS[command], *(shlex.quote(a.replace("\\", "/")) for a in args)])
    # A run of this copy whose caller gave up (a gate's time limit) still goes on there: it ends first.
    script = (f"{PATHS}; pkill -f '[c]{COPIES[1:]}/{name}/'; "
              f"cd {there} && export FOREMAN_REPO_ROOT=$HOME/{BASE}/main && "
              f"exec caffeinate -i nice -n 5 {line}")
    code = subprocess.run(["ssh", *SSH, host, script], stdin=subprocess.DEVNULL).returncode
    if code == 255:
        raise home.InfraError("the Mac stopped answering: run the check here")
    if command == "smoke":
        out = tree / "local" / "selftest-mac"
        r = _ssh(host, f"tar -C {there}/local/selftest -cf - .")
        if r.returncode == 0:
            shutil.rmtree(out, ignore_errors=True)
            out.mkdir(parents=True)
            with tarfile.open(fileobj=io.BytesIO(r.stdout)) as t:
                t.extractall(out, filter="data")
            print(f"the Mac's pictures and selftest.json: {out}")
    return code


def must_take(tree: Path, alone: bool = False) -> None:
    """InfraError when the Mac is not for this tree or has no room."""
    if not fits(tree):
        raise home.InfraError("this tree is older than the self-test's Mac rules")
    if not has_room(alone):
        raise home.InfraError("the Mac has no room")


def shared_smoke(tree: Path, args: list[str]) -> int:
    """The self-test on the Mac while this PC builds the Windows program: it passes when both do. InfraError when the
    Mac is not for this tree or has no room: the caller runs it here."""
    must_take(tree, alone=True)
    with ThreadPoolExecutor(1) as pool:
        built = pool.submit(build.build, tree)
        code = run(tree, "smoke", args)
        if not built.result():
            print("FAIL  the Windows program was not built")
            return 1
    return code
