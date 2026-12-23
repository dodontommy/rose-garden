"""Scenarios, and the reference trace MAME makes of one. Gate machinery: locked, changed only by a person."""

from __future__ import annotations

import hashlib
import os
import shutil
import subprocess
import tempfile
import time
import tomllib
from dataclasses import dataclass
from pathlib import Path

from ibtools import home

# The reference is MAME's SH-3 interpreter. Its recompiler (the default) gives different timing: the first picture
# at frame 600, the interpreter at 538 (docs/notes/findings.md).
MAME_FLAGS = ("-nodrc", "-video", "none", "-sound", "none", "-nothrottle", "-skip_gameinfo")

# The clock chip's start time in every reference run: 2005-03-22 12:00:00 UTC, as seconds since 1970. MAME turns it
# into this PC's local time, so traces are only comparable between machines in the same time zone.
CLOCK = 1111492800

# The reference sound: MAME's -wavwrite at the sound chip's own rate (16.384 MHz / 1024), 16-bit mono.
WAV_RATE = 16000

# button -> (port, field) as MAME's cv1k driver names them
BUTTONS = {
    "coin1": (":PORT_C", "Coin 1"),
    "coin2": (":PORT_C", "Coin 2"),
    "start1": (":PORT_C", "1 Player Start"),
    "start2": (":PORT_C", "2 Players Start"),
    "service1": (":PORT_C", "Service 1"),
    "test": (":PORT_C", "Service 2"),
    **{f"p1_{k}": (":PORT_D", f"P1 {v}") for k, v in
       {"up": "Up", "down": "Down", "left": "Left", "right": "Right",
        "b1": "Button 1", "b2": "Button 2", "b3": "Button 3", "b4": "Button 4"}.items()},
    **{f"p2_{k}": (":PORT_L", f"P2 {v}") for k, v in
       {"up": "Up", "down": "Down", "left": "Left", "right": "Right",
        "b1": "Button 1", "b2": "Button 2", "b3": "Button 3", "b4": "Button 4"}.items()},
}


class ScenarioError(ValueError):
    pass


@dataclass(frozen=True)
class Scenario:
    frames: int
    events: tuple[tuple[int, str, int], ...]  # (frame, button, 1 pressed / 0 released), sorted
    game: str = "ibara"  # MAME's set name (home.GAMES)

    def flat(self) -> str:
        """The runner's input file: one `<frame> <button> <0|1>` per line. The state holds from that frame on."""
        return "".join(f"{f} {b} {v}\n" for f, b, v in self.events)


def load_scenario(path: Path) -> Scenario:
    try:
        data = tomllib.loads(path.read_text(encoding="utf-8"))
    except (OSError, tomllib.TOMLDecodeError) as e:
        raise ScenarioError(f"{path}: {e}") from e
    unknown = set(data) - {"frames", "input", "game"}
    if unknown:
        raise ScenarioError(f"{path}: unknown key `{sorted(unknown)[0]}`")
    frames = data.get("frames")
    if not isinstance(frames, int) or isinstance(frames, bool) or not 1 <= frames <= 400_000:
        raise ScenarioError(f"{path}: `frames` must be 1 to 400000")
    game = data.get("game", "ibara")
    if game not in home.GAMES:
        raise ScenarioError(f"{path}: `game` must be one of {', '.join(home.GAMES)}")
    events: list[tuple[int, str, int]] = []
    for i, item in enumerate(data.get("input", [])):
        if set(item) != {"frame", "button", "hold"}:
            raise ScenarioError(f"{path}: input {i} needs exactly frame, button, hold")
        frame, button, hold = item["frame"], item["button"], item["hold"]
        if button not in BUTTONS:
            raise ScenarioError(f"{path}: input {i}: unknown button `{button}`")
        if not all(isinstance(v, int) and not isinstance(v, bool) for v in (frame, hold)) or frame < 1 or hold < 1:
            raise ScenarioError(f"{path}: input {i}: frame and hold must be positive whole numbers")
        events += [(frame, button, 1), (frame + hold, button, 0)]
    events.sort()
    return Scenario(frames, tuple(e for e in events if e[0] <= frames), game)


def _lua_string(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def _fill(name: str, values: dict[str, str]) -> str:
    text = (Path(__file__).parent / name).read_text(encoding="utf-8")
    for key, value in values.items():
        text = text.replace(f"@{key}@", value)
    return text


def _record_script(sc: Scenario) -> str:
    by_frame: dict[int, list[str]] = {}
    for frame, button, value in sc.events:
        port, field = BUTTONS[button]
        by_frame.setdefault(frame, []).append(f"{{{_lua_string(port)}, {_lua_string(field)}, {value}}}")
    events = "{" + ", ".join(f"[{f}] = {{{', '.join(v)}}}" for f, v in sorted(by_frame.items())) + "}"
    return _fill("record.lua", {"FRAMES": str(sc.frames), "EVENTS": events})


def _trace_script(sc: Scenario, out: Path, snaps: dict[int, Path]) -> str:
    snap = "{" + ", ".join(f"[{f}] = {_lua_string(str(p))}" for f, p in sorted(snaps.items())) + "}"
    return _fill("trace.lua", {"FRAMES": str(sc.frames), "OUT": _lua_string(str(out)), "SNAPS": snap})


def _sha(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


def _mame_version(mame: Path) -> str:
    r = subprocess.run([str(mame), "-version"], capture_output=True, text=True, cwd=mame.parent)
    if r.returncode != 0:
        raise home.InfraError(f"{mame} -version failed")
    return r.stdout.strip()


def run_mame(sc: Scenario, out: Path, snaps: dict[int, Path] | None = None,
             cpu: tuple[int, int, Path] | None = None, wav: Path | None = None, drc: bool = False) -> None:
    """One fresh MAME run of the scenario (new NVRAM, the reference clock), writing the trace to ``out``.

    Two passes, because the game copies the clock chip's time into its memory and MAME starts that chip from the PC's
    clock: pass 1 plays the inputs while MAME records them; the recording's start time is then set to CLOCK; pass 2
    plays the recording back, which starts the chip at CLOCK, and traces it.

    ``drc`` runs MAME's recompiler instead of its interpreter: the only path with the SH-3's cache and memory
    timing model (sh7709s.cpp, ``access_penalty``), so its frames fall behind the interpreter's where the CPU is
    busy. Used by the pace comparison only."""
    cfg = home.local()
    flags = tuple(f for f in MAME_FLAGS if not (drc and f == "-nodrc"))
    low = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    with tempfile.TemporaryDirectory(prefix="ibara-mame-") as tmp:
        t = Path(tmp)
        raw = t / "trace.txt"
        (t / "record.lua").write_text(_record_script(sc), encoding="utf-8")
        (t / "trace.lua").write_text(_trace_script(sc, raw, snaps or {}), encoding="utf-8")

        def mame(nvram: str, *args: str) -> subprocess.CompletedProcess[str]:
            cmd = [str(cfg.mame), sc.game, *flags, "-rompath", str(home.romset(sc.game).parent),
                   "-nvram_directory", str(t / nvram), "-cfg_directory", str(t / "cfg"),
                   "-input_directory", str(t), *args]
            return subprocess.run(cmd, capture_output=True, text=True, cwd=cfg.mame.parent,
                                  timeout=600 + sc.frames, creationflags=low)

        r = mame("nvram1", "-record", "run.inp", "-autoboot_script", str(t / "record.lua"))
        inp = t / "run.inp"
        if r.returncode != 0 or not inp.is_file():
            raise home.InfraError(f"MAME did not record the inputs (exit {r.returncode}): {r.stderr.strip()[-400:]}")
        data = bytearray(inp.read_bytes())
        if data[:8] != b"MAMEINP\0":
            raise home.InfraError("MAME's input recording has an unknown format")
        data[8:16] = CLOCK.to_bytes(8, "little")
        inp.write_bytes(data)
        if cpu is not None:
            first, last, cpu_out = cpu
            cpu_out.parent.mkdir(parents=True, exist_ok=True)
            (t / "cputrace.lua").write_text(_fill("cputrace.lua", {
                "FIRST": str(first), "LAST": str(last), "OUT": _lua_string(cpu_out.resolve().as_posix())}), "utf-8")
            r = mame("nvram2", "-playback", "run.inp", "-debug", "-debugger", "none",
                     "-autoboot_script", str(t / "cputrace.lua"))
            if r.returncode != 0 or not cpu_out.is_file():
                raise home.InfraError(f"MAME did not write the CPU trace (exit {r.returncode})")
            return
        sound = () if wav is None else ("-wavwrite", str(t / "run.wav"), "-samplerate", str(WAV_RATE))
        r = mame("nvram2", "-playback", "run.inp", "-autoboot_script", str(t / "trace.lua"), *sound)
        text = raw.read_text(encoding="utf-8") if raw.is_file() else ""
        if r.returncode != 0 or not text.endswith("# end\n"):
            raise home.InfraError(f"MAME did not finish the trace (exit {r.returncode}): {r.stderr.strip()[-400:]}")
        out.parent.mkdir(parents=True, exist_ok=True)
        part = out.with_name(f"{out.name}.{os.getpid()}.part")
        part.write_text(text, encoding="utf-8")
        os.replace(part, out)
        if wav is not None:
            if not (t / "run.wav").is_file():
                raise home.InfraError("MAME did not write the sound")
            shutil.copyfile(t / "run.wav", part)
            os.replace(part, wav)


def reference_key(sc: Scenario, drc: bool = False) -> str:
    cfg = home.local()
    lua = "".join((Path(__file__).parent / n).read_text(encoding="utf-8") for n in ("record.lua", "trace.lua"))
    return hashlib.sha256("\n".join(
        [_mame_version(cfg.mame), " ".join(MAME_FLAGS), _sha(home.romset(sc.game)), lua, str(CLOCK),
         time.strftime("%z"), str(sc.frames), sc.flat(), *(["drc"] if drc else []),
         *([sc.game] if sc.game != "ibara" else [])]
    ).encode()).hexdigest()[:24]


def reference_wav(sc: Scenario) -> Path:
    """The cached reference sound of the scenario (WAV_RATE, 16-bit mono), made on first use."""
    path = home.cache_dir() / f"{reference_key(sc)}.wav"
    if not path.is_file():
        run_mame(sc, home.cache_dir() / f"{reference_key(sc)}.trace", wav=path)
    return path


def reference(sc: Scenario, drc: bool = False) -> Path:
    """The cached reference trace of the scenario, made on first use (``drc``: MAME's recompiler's)."""
    key = reference_key(sc, drc)
    path = home.cache_dir() / f"{key}.trace"
    if not path.is_file():
        run_mame(sc, path, drc=drc)
    return path


def clock_text() -> str:
    """The reference clock as the chip holds it: this PC's local time for CLOCK, `YYYY-MM-DDTHH:MM:SS`."""
    return time.strftime("%Y-%m-%dT%H:%M:%S", time.localtime(CLOCK))


def unpack_roms(game: str = "ibara") -> Path:
    """The ROM set's files in corpus/<game>, for the runner."""
    d = home.rom_dir(game)
    if not (d / f"{game}_u4").is_file():
        d.mkdir(parents=True, exist_ok=True)
        shutil.unpack_archive(home.romset(game), d, "zip")
    return d
