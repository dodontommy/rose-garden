"""Machine-wide slots for the checks' long processes, so any number of gates and worker sessions may run at once and
together never use more than half the cores. Gate machinery: locked, changed only by a person.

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
    while True:
        for i in range(SLOTS):
            with (folder / f"{i}.lock").open("ab") as f:
                f.seek(0)
                if _take(f):
                    yield  # closing the file releases it
                    return
        time.sleep(0.2)
