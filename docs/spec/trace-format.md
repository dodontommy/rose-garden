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
