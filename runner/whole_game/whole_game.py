"""Whole games, from power-on through a credit's ending, played by our machine and by MAME (README.md).

uv run python runner/whole_game/whole_game.py COMMAND [GAME ...] [options]

  bot GAME...       play a credit with whole-game-bot and write runner/whole_game/GAME.list
  mame GAME...      MAME plays each list (its interpreter; --drc its recompiler; --sound also the sound), in pieces
  compare GAME...   our machine plays each list; every frame's work RAM and picture against MAME's interpreter, and
                    the sound; with --pace, the cache timing against MAME's recompiler by checks/m4.toml's rule
  crcs GAME...      write runner/whole_game/GAME.crc from MAME's interpreter trace: a line a second
  replay [GAME...]  our machine alone plays each list (all three by default) and is compared with GAME.crc

GAME is ibara, ibarablk or pinkswts. The runner holds one of the machine's slots (ibtools.slots) at low priority; MAME
holds none, at idle priority. MAME's pieces are kept in the main tree's corpus/whole_game/, named by everything they
depend on, and made only when missing, so a stopped run goes on where it was; the runner's in build/whole_game/.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

from ibtools import build, check, home, oracle, slots

HERE = Path(__file__).resolve().parent
LETTERS = {"c": "coin1", "s": "start1", "u": "p1_up", "d": "p1_down", "l": "p1_left", "r": "p1_right",
           "1": "p1_b1", "2": "p1_b2", "3": "p1_b3", "4": "p1_b4"}
CRC_EVERY = 60  # the stored CRCs: one a second
LOW = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)  # the runner's
IDLE = getattr(subprocess, "IDLE_PRIORITY_CLASS", 0)  # MAME's (the conductor: it holds no slot)


class ListError(ValueError):
    pass


@dataclass(frozen=True)
class GameList:
    """A whole game's list (README.md, "The lists")."""
    game: str
    frames: int
    runs: tuple[tuple[int, str], ...]                    # (frames, buttons held) from frame 1 on
    pokes: tuple[tuple[int, int, int, int, bytes], ...]  # (first, every, last, address, bytes)

    def events(self) -> list[tuple[int, str, int]]:
        """(frame, button, 1 down / 0 up): the changes, as a scenario's inputs and the runner's --inputs give them."""
        out: list[tuple[int, str, int]] = []
        held: set[str] = set()
        frame = 1
        for n, letters in self.runs:
            now = {LETTERS[c] for c in letters if c != "-"}
            out += [(frame, b, 0) for b in sorted(held - now)] + [(frame, b, 1) for b in sorted(now - held)]
            held, frame = now, frame + n
        return sorted(out)

    def poke_list(self) -> list[tuple[int, int, bytes]]:
        """(frame, address, bytes) for every write, in frame order (the order of the list's lines within a frame)."""
        out = [(f, a, b) for first, every, last, a, b in self.pokes for f in range(first, last + 1, every)]
        return sorted(out, key=lambda p: p[0])

    def scenario(self) -> oracle.Scenario:
        return oracle.Scenario(self.frames, tuple(e for e in self.events() if e[0] <= self.frames), self.game)

    def cut(self, frames: int | None) -> GameList:
        """The list's first `frames` frames (a short piece, to try things on)."""
        if not frames or frames >= self.frames:
            return self
        runs, left = [], frames
        for n, b in self.runs:
            if left <= 0:
                break
            runs.append((min(n, left), b))
            left -= n
        pokes = tuple((f, e, min(last, frames), a, d) for f, e, last, a, d in self.pokes if f <= frames)
        return GameList(self.game, frames, tuple(runs), pokes)

    def text_hash(self) -> str:
        h = hashlib.sha256(f"{self.game} {self.frames}\n".encode())
        h.update(repr(self.runs).encode() + repr(self.pokes).encode())
        return h.hexdigest()


def list_path(game: str) -> Path:
    return HERE / f"{game}.list"


def read_list(path: Path) -> GameList:
    game, frames = None, None
    runs: list[tuple[int, str]] = []
    pokes: list[tuple[int, int, int, int, bytes]] = []
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        p = line.split()
        if not p or p[0].startswith("#"):
            continue
        try:
            if p[0] == "game" and len(p) == 2 and p[1] in home.GAMES:
                game = p[1]
            elif p[0] == "frames" and len(p) == 2:
                frames = int(p[1])
            elif p[0] == "I" and len(p) == 3 and int(p[1]) > 0 and all(c in LETTERS for c in p[2].strip("-")):
                runs.append((int(p[1]), p[2]))
            elif p[0] == "P" and len(p) == 5 and ":" in p[4]:
                first, every, last = int(p[1]), int(p[2]), int(p[3])
                addr, data = p[4].split(":")
                if not (2 <= first <= last and every > 0 and 0x0C000000 <= int(addr, 16) < 0x0C800000 and data):
                    raise ValueError
                pokes.append((first, every, last, int(addr, 16), bytes.fromhex(data)))
            else:
                raise ValueError
        except ValueError:
            raise ListError(f"{path.name} line {n}: `{line}`") from None
    if game is None or frames is None or sum(r[0] for r in runs) != frames:
        raise ListError(f"{path.name}: needs `game`, `frames`, and runs that add up to the frames")
    return GameList(game, frames, tuple(runs), tuple(pokes))


def runner_files(gl: GameList, folder: Path) -> tuple[Path, Path]:
    """The runner's --inputs and --pokes files for the list."""
    folder.mkdir(parents=True, exist_ok=True)
    inputs, pokes = folder / f"{gl.game}.inputs", folder / f"{gl.game}.pokes"
    inputs.write_text("".join(f"{f} {b} {v}\n" for f, b, v in gl.events()), encoding="utf-8")
    pokes.write_text("".join(f"{f} {a:08X}:{d.hex().upper()}\n" for f, a, d in gl.poke_list()), encoding="utf-8")
    return inputs, pokes


def exe(tree: Path, name: str) -> Path:
    return tree / "build" / "release" / (f"{name}.exe" if os.name == "nt" else name)


def clock_env() -> dict[str, str]:
    return {**os.environ, "IBARA_CLOCK": oracle.clock_text()}


# --- the bot ---------------------------------------------------------------------------------------------------------

def bot(tree: Path, game: str, max_frames: int | None) -> int:
    out = list_path(game)
    work = tree / "build" / "whole_game"
    work.mkdir(parents=True, exist_ok=True)
    bot_trace = work / f"{game}-bot.trace"
    cmd = [str(exe(tree, "whole-game-bot")), "--rom-dir", str(oracle.unpack_roms(game)), "--game", game,
           "--out", str(out), "--trace", str(bot_trace)]
    if max_frames:
        cmd += ["--max-frames", str(max_frames)]
    with slots.slot():
        r = subprocess.run(cmd, env=clock_env(), creationflags=LOW)
    if r.returncode != 0:
        return r.returncode
    # The list must replay the bot's run exactly on the headless runner.
    gl = read_list(out)
    got = work / f"{game}-replay.trace"
    error = run_runner(tree, gl, got, engine="recomp")
    if error:
        print(f"{game}: {error}")
        return 1
    a, b = check.read_trace(bot_trace), check.read_trace(got)
    bad = next((f for f in range(1, gl.frames + 1) if a.get(f) != b.get(f)), None)
    if bad is not None:
        print(f"{game}: the list does not replay the bot's run: frame {bad} differs")
        return 1
    print(f"{game}: {out.relative_to(tree)} replays the bot's {gl.frames} frames exactly on ibara-headless")
    return 0


# --- our machine -----------------------------------------------------------------------------------------------------

def run_runner(tree: Path, gl: GameList, out: Path, timing: str = "interpreter", engine: str = "interpreter",
               wav: Path | None = None) -> str | None:
    """ibara-headless plays the list; the trace in `out`. An error text, or None."""
    inputs, pokes = runner_files(gl, out.parent / f"{out.stem}-files")
    cmd = [str(build.runner_exe(tree)), "--rom-dir", str(oracle.unpack_roms(gl.game)), "--game", gl.game,
           "--inputs", str(inputs), "--pokes", str(pokes), "--frames", str(gl.frames), "--trace", str(out),
           "--cpu-timing", timing, "--engine", engine]
    if wav is not None:
        cmd += ["--wav", str(wav)]
    with slots.slot():
        r = subprocess.run(cmd, capture_output=True, text=True, env=clock_env(), creationflags=LOW)
    if r.returncode != 0:
        return f"ibara-headless exited {r.returncode}: {(r.stderr or r.stdout).strip()[-300:]}"
    return None


# --- MAME ------------------------------------------------------------------------------------------------------------

def _lua_button(button: str, value: int) -> str:
    port, field = oracle.BUTTONS[button]
    return f"{{{oracle._lua_string(port)}, {oracle._lua_string(field)}, {value}}}"


def _trace_script(gl: GameList, out: Path, start: int, trace_from: int, last: int, save: str, load: str) -> str:
    """trace.lua for one process: frames start..last run (from power-on, or from the state `load` saved after frame
    start-1), those from trace_from traced, the state `save` written after frame last."""
    speedup = 0x0C000000 + {"ibara": 0x022F0}.get(gl.game, 0x02310)  # runner/game.cpp, install_speedups
    held = dict.fromkeys(LETTERS.values(), 0)
    later: dict[int, list[str]] = {}
    for f, b, v in gl.events():
        if f <= start:
            held[b] = v
        elif f <= last:
            later.setdefault(f, []).append(_lua_button(b, v))
    by_frame: dict[int, list[str]] = {}
    for f, a, d in gl.poke_list():
        if start < f <= last + 1:
            by_frame.setdefault(f, []).append(f"{{0x{a:08X}, {{{', '.join(str(x) for x in d)}}}}}")
    values = {"START": str(start), "TRACE_FROM": str(trace_from), "LAST": str(last), "SAVE_AT": str(last),
              "SAVE": oracle._lua_string(save), "LOAD": oracle._lua_string(load), "SPEEDUP": f"0x{speedup:08X}",
              "OUT": oracle._lua_string(str(out)),
              "NOW": "{" + ", ".join(_lua_button(b, v) for b, v in sorted(held.items())) + "}" if load else "{}",
              "EVENTS": "{" + ", ".join(f"[{f}] = {{{', '.join(v)}}}" for f, v in sorted(later.items())) + "}"
              if load else "{}",
              "POKES": "{" + ", ".join(f"[{f}] = {{{', '.join(v)}}}" for f, v in sorted(by_frame.items())) + "}"}
    text = (HERE / "trace.lua").read_text(encoding="utf-8")
    for k, v in values.items():
        text = text.replace(f"@{k}@", v)
    return text


# MAME traces a list in segments of this many frames, each a short process of its own, so that a run stopped part way
# (a whole game takes MAME hours on a busy PC) goes on from what was made. First a chain of untraced processes, several
# times as fast as traced ones, saves MAME's state ahead of each segment; then the segments are traced side by side,
# each from its state. A segment starts from the state saved two frames before its first and runs the frame between
# untraced: a state holds no screen bitmap, and a frame's `fb` hashes the drawing of the frame before
# (findings.md, "Whole games").
SEGMENT = 10_000
# Each segment is traced in pieces of this many frames, each a process from the segment's state that runs the frames
# before the piece untraced: a traced segment took longer than a session of this task lasted.
PIECE = 2_500
JOBS = 3  # MAME processes at once for each game, each at idle priority and holding no slot (the conductor's rule)
# MAME's recompiler is never started from a state: a state holds no recompiled code, so after a load the recompiler
# makes its blocks again from wherever the CPU then is, and the cycles it counts depend on where its blocks begin
# (findings.md, "The CPU's cache timing", the branches not taken); a run from a state was not shown to equal an unbroken
# one. So each of its pieces runs from power-on, untraced up to the piece (one recording of the whole list).
DRC_PIECE = 25_000


def segments(gl: GameList) -> list[tuple[int, int]]:
    return [(f, min(f + SEGMENT - 1, gl.frames)) for f in range(1, gl.frames + 1, SEGMENT)]


def mame_key(gl: GameList, drc: bool) -> str:
    """Everything MAME's run of the list depends on, as oracle.reference_key names a scenario's."""
    cfg = home.local()
    lua = (HERE / "trace.lua").read_text(encoding="utf-8") + (Path(oracle.__file__).parent / "record.lua").read_text(
        encoding="utf-8")
    flags = " ".join(f for f in oracle.MAME_FLAGS if not (drc and f == "-nodrc"))
    return hashlib.sha256("\n".join(
        [oracle._mame_version(cfg.mame), flags, oracle._sha(home.romset(gl.game)), lua, str(oracle.CLOCK),
         time.strftime("%z"), gl.text_hash(), "drc" if drc else "interpreter",
         f"from power-on, pieces {DRC_PIECE}" if drc else f"segments {SEGMENT}"]
    ).encode()).hexdigest()[:24]


def mame_dir() -> Path:
    d = home.main_tree() / "corpus" / "whole_game"
    d.mkdir(parents=True, exist_ok=True)
    return d


def mame_path(gl: GameList, drc: bool) -> Path:
    return mame_dir() / f"{gl.game}-{'drc' if drc else 'interp'}-{mame_key(gl, drc)}.trace"


def _record(gl: GameList, drc: bool, inp: Path) -> None:
    """Pass 1: MAME records the list's inputs (record.lua); the recording's start time is set to the reference clock."""
    if inp.is_file():
        return
    with tempfile.TemporaryDirectory(prefix="ibara-whole-") as tmp:
        t = Path(tmp)
        (t / "record.lua").write_text(oracle._record_script(gl.scenario()), encoding="utf-8")
        r = _mame(gl, drc, t, None, "-record", "run.inp", "-autoboot_script", str(t / "record.lua"))
        if r.returncode != 0 or not (t / "run.inp").is_file():
            raise home.InfraError(f"MAME did not record the inputs (exit {r.returncode}): {r.stderr[-400:]}")
        data = bytearray((t / "run.inp").read_bytes())
        if data[:8] != b"MAMEINP\0":
            raise home.InfraError("MAME's input recording has an unknown format")
        data[8:16] = oracle.CLOCK.to_bytes(8, "little")
        inp.with_suffix(".part").write_bytes(data)
        os.replace(inp.with_suffix(".part"), inp)


def mame_sound(gl: GameList) -> Path:
    """MAME's sound of the whole list, power-on to the last frame, at WAV_RATE: one untraced process from power-on,
    as fast as MAME runs. (Not from the segments: after a state is loaded MAME writes its sound file at 48 kHz,
    resampled, whatever -samplerate says; findings.md, "Whole games".) Kept; made only when missing."""
    wav = mame_path(gl, False).with_suffix(".wav")
    if not wav.is_file():
        parts = mame_dir() / "parts"
        parts.mkdir(exist_ok=True)
        inp = parts / f"{wav.stem}-whole.inp"
        _record(gl, False, inp)
        _mame_process(gl, False, inp, None, 1, gl.frames + 1, gl.frames, None, None, wav)
    return wav


def run_mame(gl: GameList, drc: bool) -> Path:
    """MAME plays the list as oracle.run_mame plays a scenario: pass 1 records the inputs, the recording's start time
    is set to the reference clock, pass 2 plays it back and traces it; here in segments (above), with the list's pokes
    written by our own trace script at the end of the frame before theirs. The recording, the states and each
    segment's trace are kept in corpus/whole_game/parts/; nothing there is made again. Returns the whole trace."""
    trace = mame_path(gl, drc)
    if trace.is_file():
        return trace
    parts = mame_dir() / "parts"
    parts.mkdir(exist_ok=True)
    stem = trace.stem
    if drc:
        return _drc_pieces(gl, trace, parts)
    segs = segments(gl)
    inp = parts / f"{stem}.inp"
    _record(gl.cut(SEGMENT + 2), drc, inp)

    def state(i: int) -> Path:  # saved after frame segs[i][0] - 2
        return parts / f"{stem}-s{i}.sta"

    for i in range(1, len(segs)):
        if not state(i).is_file():
            start = 1 if i == 1 else segs[i - 1][0] - 1
            _mame_process(gl, drc, inp, None if i == 1 else state(i - 1), start, gl.frames + 1, segs[i][0] - 2,
                          state(i), None)

    pieces = [(f, min(f + PIECE - 1, gl.frames)) for f in range(1, gl.frames + 1, PIECE)]

    def piece(j: int) -> None:
        a, b = pieces[j]
        i = (a - 1) // SEGMENT  # the segment it is in: from its state (saved after frame segs[i][0] - 2)
        out = parts / f"{stem}-p{j}"
        if not out.with_suffix(".trace").is_file():
            _mame_process(gl, drc, inp, state(i) if i else None, segs[i][0] - 1 if i else 1, a, b, None, out)

    with ThreadPoolExecutor(JOBS) as pool:
        list(pool.map(piece, range(len(pieces))))
    return _join(trace, parts, len(pieces))


def _drc_pieces(gl: GameList, trace: Path, parts: Path) -> Path:
    """MAME's recompiler's trace of the list, in pieces of DRC_PIECE frames each run from power-on (above)."""
    stem = trace.stem
    inp = parts / f"{stem}-whole.inp"
    _record(gl, True, inp)
    pieces = [(f, min(f + DRC_PIECE - 1, gl.frames)) for f in range(1, gl.frames + 1, DRC_PIECE)]

    def piece(j: int) -> None:
        out = parts / f"{stem}-p{j}"
        if not out.with_suffix(".trace").is_file():
            _mame_process(gl, True, inp, None, 1, pieces[j][0], pieces[j][1], None, out)

    with ThreadPoolExecutor(JOBS) as pool:
        list(pool.map(piece, reversed(range(len(pieces)))))  # the longest first
    return _join(trace, parts, len(pieces))


def _join(trace: Path, parts: Path, count: int) -> Path:
    lines = ["# ibara-trace 1\n"]
    for j in range(count):
        text = (parts / f"{trace.stem}-p{j}.trace").read_text(encoding="utf-8")
        lines += [x for x in text.splitlines(True) if x.startswith("F ")]
    lines.append("# end\n")
    trace.with_suffix(".part").write_text("".join(lines), encoding="utf-8")
    os.replace(trace.with_suffix(".part"), trace)
    return trace


MAMES = threading.Semaphore(4)  # one run's MAMEs at once: 0.6 GB each; nine left the PC out of memory


def _mame(gl: GameList, drc: bool, t: Path, states: Path | None, *args: str) -> subprocess.CompletedProcess[str]:
    cfg = home.local()
    flags = tuple(f for f in oracle.MAME_FLAGS if not (drc and f == "-nodrc"))
    cmd = [str(cfg.mame), gl.game, *flags, "-rompath", str(home.romset(gl.game).parent),
           "-nvram_directory", str(t / "nvram"), "-cfg_directory", str(t / "cfg"), "-input_directory", str(t),
           *(("-state_directory", str(states)) if states else ()), *args]
    # No slot (the conductor, 2026-12-23): a recording takes hours, and six of them held six of the PC's eight
    # slots, so every task's checks waited. At idle priority they take only what the checks leave.
    with MAMES:
        return subprocess.run(cmd, capture_output=True, text=True, cwd=cfg.mame.parent, creationflags=IDLE)


def _mame_process(gl: GameList, drc: bool, inp: Path, load: Path | None, start: int, trace_from: int, last: int,
                  save: Path | None, out: Path | None, wav: Path | None = None) -> None:
    """MAME runs frames start..last, from power-on playing `inp` back or from the state `load`; traces from
    trace_from to `out`.trace; saves its state at the end in `save`; writes its sound to `wav`."""
    with tempfile.TemporaryDirectory(prefix="ibara-whole-") as tmp:
        t = Path(tmp)
        states = t / "sta"
        (states / gl.game).mkdir(parents=True)
        raw = t / "trace.txt"
        if load:
            shutil.copyfile(load, states / gl.game / "load.sta")
        script = _trace_script(gl, raw, start, trace_from, last, "save" if save else "", "load" if load else "")
        (t / "trace.lua").write_text(script, encoding="utf-8")
        sound = ("-wavwrite", str(t / "run.wav"), "-samplerate", str(oracle.WAV_RATE)) if wav else ()
        playback = () if load else ("-playback", inp.name)
        if not load:
            shutil.copyfile(inp, t / inp.name)
        r = _mame(gl, drc, t, states, *playback, "-autoboot_script", str(t / "trace.lua"), *sound)
        text = raw.read_text(encoding="utf-8") if raw.is_file() else ""
        if r.returncode != 0 or not text.endswith("# end\n"):
            raise home.InfraError(f"MAME did not finish frames {start}-{last} (exit {r.returncode}): "
                                  f"{(r.stderr + r.stdout)[-400:]}")
        if save:
            if not (states / gl.game / "save.sta").is_file():
                raise home.InfraError(f"MAME did not save its state after frame {last}")
            shutil.copyfile(states / gl.game / "save.sta", save.with_suffix(".part"))
            os.replace(save.with_suffix(".part"), save)
        if wav:
            if not (t / "run.wav").is_file():
                raise home.InfraError("MAME did not write the sound")
            shutil.copyfile(t / "run.wav", wav.with_suffix(".wavpart"))
            os.replace(wav.with_suffix(".wavpart"), wav)
        if out:
            out.with_suffix(".part").write_text(text, encoding="utf-8")
            os.replace(out.with_suffix(".part"), out.with_suffix(".trace"))


# --- comparisons -----------------------------------------------------------------------------------------------------

def whole_case(gl: GameList, compare: tuple[str, ...], timing: str = "interpreter") -> check.Case:
    return check.Case("whole_game", gl.game, "runner", list_path(gl.game), 1, gl.frames, compare, timing)


def compare(tree: Path, gl: GameList, pace: bool, no_sound: bool) -> bool:
    work = tree / "build" / "whole_game"
    work.mkdir(parents=True, exist_ok=True)
    if pace:
        ref = run_mame(gl, drc=True)
        got = work / f"{gl.game}-{gl.frames}-cache.trace"
        error = run_runner(tree, gl, got, timing="cache")
        if error:
            print(f"{gl.game} pace: {error}")
            return False
        diff = check.pace_difference(check.read_trace(ref), check.read_trace(got), whole_case(gl, ("pace",), "cache"))
        print(f"{gl.game} pace: {diff or f'keeps pace with MAME recompiler over {gl.frames} frames'}")
        return diff is None
    ref = run_mame(gl, drc=False)
    got, wav = work / f"{gl.game}-{gl.frames}-interp.trace", work / f"{gl.game}-{gl.frames}-interp.wav"
    error = run_runner(tree, gl, got, wav=wav)
    if error:
        print(f"{gl.game}: {error}")
        return False
    a, b = check.read_trace(ref), check.read_trace(got)
    diff = check.first_difference(a, b, whole_case(gl, ("ram", "fb")))
    if diff:
        print(f"{gl.game}: {diff}")
        return False
    print(f"{gl.game}: {gl.frames} frames, work RAM and picture equal MAME's interpreter in every frame", flush=True)
    if no_sound:
        return True
    adiff = check.audio_difference(check.read_wav(mame_sound(gl)), check.read_wav(wav), whole_case(gl, ("audio",)))
    print(f"{gl.game} sound: {adiff or f'equal to MAME, sample for sample, over all {gl.frames} frames'}")
    return adiff is None


# --- the stored CRCs and the replay -----------------------------------------------------------------------------------

def crc_path(game: str) -> Path:
    return HERE / f"{game}.crc"


def write_crcs(gl: GameList) -> None:
    ref = mame_path(gl, drc=False)
    if not ref.is_file():
        raise ListError(f"{gl.game}: MAME's trace of this list is not made yet (run `mame {gl.game}`)")
    t = check.read_trace(ref)
    frames = [f for f in range(CRC_EVERY, gl.frames + 1, CRC_EVERY)] + ([gl.frames] if gl.frames % CRC_EVERY else [])
    lines = [f"# MAME's interpreter's work RAM and picture CRCs of {gl.game}.list, frame ram fb, one a second.\n",
             f"list {gl.text_hash()[:16]}\n"]
    lines += [f"{f} {t[f]['ram']} {t[f]['fb']}\n" for f in frames]
    crc_path(gl.game).write_text("".join(lines), encoding="utf-8")


def replay(tree: Path, games: list[str], engine: str) -> int:
    work = tree / "build" / "whole_game"
    work.mkdir(parents=True, exist_ok=True)

    def one(game: str) -> tuple[str, bool, str]:
        start = time.monotonic()
        gl = read_list(list_path(game))
        stored: dict[int, tuple[str, str]] = {}
        tag = None
        for line in crc_path(game).read_text(encoding="utf-8").splitlines():
            p = line.split()
            if p and p[0] == "list":
                tag = p[1]
            elif p and not p[0].startswith("#"):
                stored[int(p[0])] = (p[1], p[2])
        if tag != gl.text_hash()[:16]:
            return game, False, f"{crc_path(game).name} was not made from this {list_path(game).name}"
        out = work / f"{game}-replay-{engine}.trace"
        error = run_runner(tree, gl, out, engine=engine)
        if error:
            return game, False, error
        got = check.read_trace(out)
        for f in sorted(stored):
            have = got.get(f)
            if have is None:
                return game, False, f"frame {f}: missing from the runner's trace"
            what = [k for k, i in (("ram", 0), ("fb", 1)) if have[k] != stored[f][i]]
            if what:
                before = max((g for g in stored if g < f), default=0)
                return game, False, (f"frame {f}: {' and '.join(what)} differ from MAME's (equal at frame {before}): "
                                     f"the first difference is in frames {before + 1}-{f}")
        return game, True, (f"{len(stored)} CRCs over {gl.frames} frames equal MAME's "
                            f"({time.monotonic() - start:.0f} s, {engine})")

    with ThreadPoolExecutor(len(games)) as pool:
        results = list(pool.map(one, games))
    for game, ok, text in results:
        print(f"{'PASS' if ok else 'FAIL'}  {game}: {text}")
    return 0 if all(ok for _, ok, _ in results) else 1


def main() -> int:
    global SEGMENT
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")  # type: ignore[union-attr]
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["bot", "mame", "compare", "crcs", "replay"])
    ap.add_argument("games", nargs="*", metavar="GAME", help=f"{', '.join(home.GAMES)} (default: all three)")
    ap.add_argument("--drc", action="store_true", help="mame: MAME's recompiler, for the pace comparison")
    ap.add_argument("--pace", action="store_true", help="compare: the cache timing against MAME's recompiler")
    ap.add_argument("--sound", action="store_true", help="mame: also MAME's sound of the whole list (untraced)")
    ap.add_argument("--no-sound", action="store_true", help="compare: work RAM and picture only")
    ap.add_argument("--max-frames", type=int, help="bot: give up after this many frames")
    ap.add_argument("--engine", choices=["recomp", "interpreter"], default="recomp",
                    help="replay: the CPU engine (the recompiler computes the interpreter's frames, sooner)")
    ap.add_argument("--build", action="store_true", help="build the tree first")
    ap.add_argument("--frames", type=int, help="mame, compare: only the list's first N frames (a short piece)")
    ap.add_argument("--list", type=Path, help="mame, compare: this list instead of the game's own (one game)")
    ap.add_argument("--segment", type=int, help=f"mame, compare: MAME's segments of N frames (default {SEGMENT})")
    a = ap.parse_args()
    if a.segment:
        SEGMENT = a.segment
    games = list(dict.fromkeys(a.games)) or list(home.GAMES)
    if any(g not in home.GAMES for g in games):
        ap.error(f"a game is one of {', '.join(home.GAMES)}")
    try:
        tree = home.tree()
        if (a.build or a.command in ("bot", "replay")) and not build.build(tree):
            print("the build failed")
            return 2
        if a.command == "bot":
            return max(bot(tree, g, a.max_frames) for g in games)
        if a.command == "replay":
            return replay(tree, games, a.engine)
        if a.list and len(games) != 1:
            ap.error("--list goes with one game")
        lists = [read_list(a.list or list_path(g)).cut(a.frames) for g in games]
        if any(gl.game != g for gl, g in zip(lists, games, strict=True)):
            ap.error("the list is of another game")
        if a.command == "mame":
            with ThreadPoolExecutor(len(lists)) as pool:
                for gl, trace in zip(lists, pool.map(lambda x: run_mame(x, a.drc), lists), strict=True):
                    print(f"{gl.game}: {trace}", flush=True)
                if a.sound:
                    for gl, wav in zip(lists, pool.map(mame_sound, lists), strict=True):
                        print(f"{gl.game}: {wav}")
            return 0
        if a.command == "crcs":
            for gl in lists:
                write_crcs(gl)
                print(crc_path(gl.game))
            return 0
        with ThreadPoolExecutor(len(lists)) as pool:
            oks = list(pool.map(lambda x: compare(tree, x, a.pace, a.no_sound), lists))
        return 0 if all(oks) else 1
    except home.InfraError as e:
        print(f"infra: {e}", file=sys.stderr)
        return home.INFRA
    except (ListError, check.CaseError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
