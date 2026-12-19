# Verified facts

Each entry says how it was checked. Add to this file; do not restate it elsewhere.

## The ROM set (MAME `ibara`, the '06. 3. 7 revision)

- `ibara_u4` 2 MB program ROM, `u2` 132 MB NAND flash, `u23` + `u24` 4 MB each of sound data. `mame -verifyroms`
  reports the set good (2026-12-18).
- MAME loads `ibara_u4` with its bytes swapped in pairs (`ROM_LOAD16_WORD_SWAP`). After the swap it is big-endian
  SH-3 code starting at address 0.
- Reset code at 0 sets up the CPU's bus registers, then copies ROM to RAM in four loops and jumps to 0x0C04EB20.
  The first loop copies 0x39508C bytes from 0xA0000000 to 0xAC000000, so the program runs from work RAM at
  `0x0C000000 + ROM offset`. Read from the disassembly (`unidasm -arch sh4be`), not yet confirmed by execution.
- Function prologues are dense from ROM offset 0x40000 to 0xC0000; 0xC0000 to 0x140000 and beyond look like data.

## The board, as MAME models it (`src/mame/cave/cv1k.cpp`, `cv1k_v.cpp`, BSD-3-Clause)

- SH7709S at 102.4 MHz, big-endian. 8 MB work RAM at 0x0C000000. Program ROM at 0. NAND I/O at 0x10000000, sound
  chip (YMZ770) at 0x10400000, clock + EEPROM chip (RTC9701) at 0x10C00000, blitter at 0x18000000.
- Screen 320 by 240, shown rotated 270 degrees. Pixel clock 6.4 MHz, 407 by 262 total.
- The blitter models how long each draw takes, from measurements of real hardware ("Blitter Research by buffi").
  That delay is what produces the game's slowdown.
- MAME flags every CV1000 game as imperfect timing.

## MAME as a reference (measured 2026-12-18, MAME 0.289)

- Headless (`-video none`) it runs about 5x real time untraced, about 0.6x with a full RAM and picture hash per frame.
- **The interpreter and the recompiler disagree.** The first picture appears at frame 538 with `-nodrc` and at frame
  600 without, and later pictures differ. The reference is the interpreter.
- **The game copies the clock into RAM.** The clock chip's time (BCD seconds, minutes, hour, weekday, day, month,
  year) is at 0x0C286500 from about frame 33. MAME starts the chip from the PC's clock, so two runs differ unless
  the clock is pinned; the reference pins it by playing back an input recording whose start time is fixed.
- With the clock pinned, two runs give identical RAM and picture hashes for 900 frames (`checks/harness.toml`).
- Inputs set from a script at the end of frame N are seen by the game during frame N+1.

## The runner (milestone 0)

- GUESS: work RAM and the picture are all zero at power-on (`runner/machine.cpp`). Not read from MAME's source
  (the session that wrote it could not fetch it). With no CPU the runner's `fb` is the CRC-32 of 320 x 240 x 3 zero
  bytes every frame; case `m0/blank-screen-before-first-picture` (frames 1-537) checks that against the reference.
  That session also could not run the check or `ibara snap`, so frame 538 as the first drawn frame still rests
  only on the measurement above.
- ROM file sizes the runner requires: `ibara_u4` 0x200000, `u2` 0x8400000, `u23` and `u24` 0x400000 each. These
  are the sizes in the first section, in hex; not yet read again from MAME's `ROM_START( ibara )`.
- GUESS: the runner keeps `u23` then `u24` with their bytes as dumped (`runner/roms.cpp`). MAME may load them with
  `ROM_LOAD16_WORD_SWAP`, as it does `ibara_u4`. Check `ROM_START( ibara )` before the sound chip uses them.
