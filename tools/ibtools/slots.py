"""Machine-wide slots for the checks' long processes, so any number of gates and worker sessions may run at once and
together never use more than half the cores. Gate machinery: locked, changed only by a person.

The checks of a task that is merging go first: everything else waits for a merge, so while one runs, no other process
takes a new slot. And what a worker runs for itself never holds more than half of them: long measurements of one task
must not keep every other task's checks waiting.

A slot is a file in the main working tree that a process holds locked; the system releases it if the process dies.
"""

from __future__ import annotations

import os
import time
from collections.abc import Iterator
from contextlib import contextmanager
from pathlib import Path
from typing import IO

from ibtools import home

SLOTS = max(2, (os.cpu_count() or 4) // 2)


def _take(f: IO[bytes]) -> bool:
    try:
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        return False
    return True


GATE = "FOREMAN_GATE_CONTEXT" in os.environ or "FOREMAN_BASE_MERGE" in os.environ  # only foreman sets these
MERGING = "regate" in os.environ.get("FOREMAN_GATE_LABEL", "")
_held: list[IO[bytes]] = []  # the merge's lock, kept until this process ends
_tries = [50]  # another process may be looking at the lock just now; later on, another gate of this merge may hold it


def _go_first(folder: Path) -> None:
    if not _held:
        f = (folder / "merge.lock").open("ab")
        f.seek(0)
        for _ in range(_tries.pop() if _tries else 1):
            if _take(f):
                _held.append(f)
                return
            time.sleep(0.05)
        f.close()


def _merge_runs(folder: Path) -> bool:
    with (folder / "merge.lock").open("ab") as f:
        f.seek(0)
        return not _take(f)


@contextmanager
def alone(path: Path) -> Iterator[None]:
    """Hold the lock file ``path``, waiting for it: two gates of one tree build one after the other."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("ab") as f:
        f.seek(0)
        while not _take(f):
            time.sleep(0.2)
        yield


@contextmanager
def slot() -> Iterator[None]:
    """Hold one slot, waiting for it as long as it takes."""
    folder = home.main_tree() / "local" / "slots"
    folder.mkdir(parents=True, exist_ok=True)
    if MERGING:
        _go_first(folder)
    while True:
        if not MERGING and _merge_runs(folder):
            time.sleep(0.5)
            continue
        for i in range(SLOTS if GATE else SLOTS - SLOTS // 2):
            with (folder / f"{i}.lock").open("ab") as f:
                f.seek(0)
                if _take(f):
                    yield  # closing the file releases it
                    return
        time.sleep(0.2)
