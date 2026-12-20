# Traces, scenarios and the runner's command line

## Scenario (`scenarios/*.toml`)

    frames = 2400            # video frames to run from power-on
    [[input]]
    frame = 900              # the button is down while frames 900..905 are emulated
    button = "coin1"
    hold = 6

Buttons: `coin1 coin2 start1 start2 service1 test`, and `p1_`/`p2_` + `up down left right b1 b2 b3 b4`.

## The runner

    ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT

- `DIR` holds the ROM set's files as MAME names them: `ibara_u4`, `u2`, `u23`, `u24`.
- `FILE` has one `<frame> <button> <0|1>` per line, sorted by frame: from that frame on the button is down (1) or up
  (0). Frame 1 is the first frame after power-on.
- It starts from power-on with factory-fresh EEPROM and NAND as the ROM set gives it, and the clock chip at the
  reference clock (below). It exits 0 after writing frame N.
- The environment variable `IBARA_CLOCK` (`YYYY-MM-DDTHH:MM:SS`, local time) is the time the clock chip holds at
  power-on; the gate always sets it. Without it the chip starts from the PC's clock, as on a real board.

## Trace

    # ibara-trace 1
    F <frame> <ram> <fb>
    ...
    # end

One `F` line per video frame, written when the frame ends (where MAME's frame-done notification is).

- `ram`: CRC-32 (zlib) of the 8 MB of work RAM at 0x0C000000, bytes in address order (big-endian memory), 8 hex digits.
- `fb`: CRC-32 of the visible 320 by 240 picture in the board's own orientation (not rotated), rows top to bottom,
  three bytes per pixel in the order blue, green, red, as MAME's screen bitmap holds them.

## The reference

MAME 0.289, SH-3 interpreter (`-nodrc`), fresh NVRAM, the scenario's inputs, and the clock chip started at
2005-03-22 12:00:00 UTC (MAME gives the chip this PC's local time for that instant). `tools/ibtools/oracle.py` is the
definition.

## Sound

A case may also compare `audio`. The runner then gets `--wav OUT` and writes everything the sound chip put out from
power-on to the end of the last frame: a WAV file, 16000 Hz (the YMZ770's own rate, 16.384 MHz / 1024), 16-bit signed,
mono, with the levels MAME's `cv1k` driver gives the speaker. The reference is MAME's own recording of the same run
(`-wavwrite`, `-samplerate 16000`). Every sample in the case's frames must be equal. MAME's file does not start at
power-on, so the comparer first finds the constant offset (at most 800 samples) at which the first sound lines up,
and holds it for the whole comparison. A case whose frames are silent in the reference is an error, not a pass.

## Pace (the CPU's cache timing)

MAME's interpreter, the reference above, has no model of the SH-3's cache and memory timing: `access_penalty` in
sh7709s.cpp is called only from the recompiler's generated code. With it the CPU is slower where it is busy, so the
game drops more frames: over the 9000-frame attract sequence the recompiler shows the same pictures up to 142
frames later than the interpreter (62 of them during boot). The recompiler cannot be matched hash for hash (it
looks for interrupts only at the ends of its blocks), so a case with `timing = "cache"` compares pace instead:
the runner is started with `--cpu-timing cache`, the reference is MAME without `-nodrc`, and every picture both
traces show (looked up by its `fb` hash, first appearance) must first appear within 4 frames of the reference's,
with at least 60% of the reference's distinct pictures appearing at all. Such a case compares nothing else.
Without `--cpu-timing cache` the runner is unchanged and every other case keeps comparing with the interpreter.
