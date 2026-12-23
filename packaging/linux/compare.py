"""Sets a Linux self-test's results beside a Windows run's of the same tree.

    uv run python packaging/linux/compare.py WINDOWS_DIR LINUX_DIR

Each folder holds a selftest.json and its pictures (`ibara smoke` leaves the Windows run's in local/selftest,
packaging/linux/build.py the Linux run's where --selftest says). For every step: whether both report it and both are
ok, every word of its note that differs (frame numbers, scores, hashes; a folder's path differs by system and is
shown too), and how far its picture differs: the share of pixels off by more than 8 in a channel, the share off by
more than 64, and the largest difference. Exits 1 when a step is missing on one side or failed on either.
"""

from __future__ import annotations

import difflib
import json
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

from build import WINDOWS_ZIP_STEPS  # packaging/linux/build.py, beside this file

WORD = re.compile(r"[^\s,;()\"]+")


def steps(folder: Path) -> dict[str, dict]:
    data = json.loads((folder / "selftest.json").read_text(encoding="utf-8"))
    return {s["name"]: s for s in data["steps"]}


def word_diff(a: str, b: str) -> list[tuple[str, str]]:
    wa, wb = WORD.findall(a), WORD.findall(b)
    out = []
    for op, i1, i2, j1, j2 in difflib.SequenceMatcher(a=wa, b=wb, autojunk=False).get_opcodes():
        if op != "equal":
            out.append((" ".join(wa[i1:i2]), " ".join(wb[j1:j2])))
    return out


def picture_diff(a: Path, b: Path) -> str:
    with Image.open(a) as ia, Image.open(b) as ib:
        if ia.size != ib.size:
            return f"sizes differ: {ia.size} and {ib.size}"
        x = np.asarray(ia.convert("RGB"), dtype=np.int16)
        y = np.asarray(ib.convert("RGB"), dtype=np.int16)
    d = np.abs(x - y).max(axis=2)
    n = d.size
    return (f"{100 * (d > 8).sum() / n:.3f}% of pixels off by >8, {100 * (d > 64).sum() / n:.3f}% by >64, "
            f"largest {int(d.max())}")


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    win_dir, lin_dir = Path(sys.argv[1]), Path(sys.argv[2])
    win, lin = steps(win_dir), steps(lin_dir)
    bad = 0
    for name in list(win) + [n for n in lin if n not in win]:
        w, x = win.get(name), lin.get(name)
        if w is None or x is None:
            why = WINDOWS_ZIP_STEPS.get(name, "") if x is None else ""
            print(f"== {name}: only on {'Linux' if w is None else 'Windows'}" + (f" (the Windows zip's: {why})"
                                                                                  if why else ""))
            bad += not why
            continue
        state = "both ok" if w["ok"] and x["ok"] else f"Windows {'ok' if w['ok'] else 'FAILED'}, Linux " \
                                                    f"{'ok' if x['ok'] else 'FAILED'}"
        bad += not (w["ok"] and x["ok"])
        diffs = word_diff(w.get("note", ""), x.get("note", ""))
        print(f"== {name}: {state}; notes {'the same' if not diffs else f'differ in {len(diffs)} places'}")
        for a, b in diffs:
            print(f"   Windows: {a[:160]}\n   Linux:   {b[:160]}")
        shots = {s for s in (w.get("shot"), x.get("shot")) if s}
        for shot in sorted(shots | {p.name for p in win_dir.glob(f"{name}*.png")}):
            pa, pb = win_dir / shot, lin_dir / shot
            if pa.is_file() and pb.is_file():
                print(f"   picture {shot}: {picture_diff(pa, pb)}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
