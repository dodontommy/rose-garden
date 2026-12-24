"""The board's checker (docs/spec/online-replays.md): plays each shared run that waits and tells the board what it is.

Run by a timer on a Linux computer; it only calls out. From the environment (a file of its own, readable by its owner
alone): BOARD, the board's address; CHECK_SECRET; ROMS, the folder with ibara.zip, ibarablk.zip and pinkswts.zip;
PROGRAM, the released RoseGarden. Each run is played by a process with no network, no home, little memory and a time
limit.
"""
import json
import os
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
from pathlib import Path

GAMES = {"ibara", "ibarablk", "pinkswts"}
SECONDS = 1500  # the board gives a run again after 30 minutes
RUNS = 20  # a turn of the timer, at most


def ask(path: str, body: object = None) -> dict | None:
    """The board's answer to a POST, or None when it has none (204)."""
    request = urllib.request.Request(
        os.environ["BOARD"].rstrip("/") + path, json.dumps(body).encode() if body is not None else b"", method="POST",
        headers={"Authorization": f"Bearer {os.environ['CHECK_SECRET']}", "Content-Type": "application/json",
                 "User-Agent": "RoseGardenCheck"})
    with urllib.request.urlopen(request, timeout=60) as r:
        return json.loads(r.read(1 << 20)) if r.status != 204 else None


def judge(game: str, replay: str) -> dict | None:
    """What the program says of the run, or None when it could not judge."""
    roms, program = Path(os.environ["ROMS"]).resolve(), Path(os.environ["PROGRAM"]).resolve()
    with tempfile.TemporaryDirectory(prefix="board-") as tmp:
        (Path(tmp) / "run").write_text(replay, encoding="ascii")
        command = ["nice", "-n", "15", "prlimit", f"--as={3 << 30}", "--core=0", "--fsize=0", "--nproc=256",
                   "unshare", "--user", "--net", "--map-current-user",
                   "env", "-i", "PATH=/usr/bin:/bin", f"HOME={tmp}", "LANG=C.UTF-8",
                   str(program), "--game", str(roms / f"{game}.zip"), "--check-replay", str(Path(tmp) / "run")]
        try:
            r = subprocess.run(command, cwd=tmp, capture_output=True, text=True, timeout=SECONDS)
        except subprocess.TimeoutExpired:
            print("  took too long", flush=True)
            return None
    if r.returncode != 0:
        print(f"  could not judge (exit {r.returncode}): {r.stderr.strip()[-300:]}", flush=True)
        return None
    if r.stderr.strip():
        print(f"  {r.stderr.strip()[-300:]}", flush=True)
    return json.loads(r.stdout)


def main() -> int:
    for _ in range(RUNS):
        run = ask("/v1/check/next")
        if run is None:
            return 0
        print(f"{run['code']} ({run['game']}, {run['name']})", flush=True)
        if run["game"] not in GAMES:
            continue
        verdict = judge(run["game"], run["replay"])
        if verdict is not None:
            print(f"  {verdict}", flush=True)
            try:
                ask(f"/v1/check/{run['code']}", verdict)
            except urllib.error.HTTPError as e:  # this run's trouble alone (taken off meanwhile, say): the next one
                print(f"  the board said {e.code}", flush=True)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except urllib.error.URLError as e:
        sys.exit(f"the board does not answer: {e}")
