# Verified facts

Each entry says how it was checked. Add to this file; do not restate it elsewhere.

## The ROM set (MAME `ibara`, the '06. 3. 7 revision)

- `ibara_u4` 2 MB program ROM, `u2` 132 MB NAND flash, `u23` + `u24` 4 MB each of sound data. `mame -verifyroms`
  reports the set good (2026-12-18).
- MAME loads `ibara_u4` with its bytes swapped in pairs (`ROM_LOAD16_WORD_SWAP`). After the swap it is big-endian
  SH-3 code starting at address 0.
- Reset code at 0 sets up the CPU's bus registers, then copies ROM to RAM in four loops and jumps to 0x0C04EB20.
  The first loop copies 0x39508C bytes from 0xA0000000 to 0xAC000000, so the program runs from work RAM at
  `0x0C000000 + ROM offset`. Read from the disassembly (`unidasm -arch sh4be`). The first loop is confirmed by
  execution (reference `ibara cputrace`, frames 1-3): 73 set-up instructions at 0xA0000000-0xA0000090, then the
  loop at 0xA0000092 (`MOV.L @R1+,R0; DT R3; MOV.L R0,@R2; BFS; ADD #4,R2`), five instructions per 4 bytes,
  which runs through all of frames 1 to 3. SR stays 0x700000F0 (BL set) throughout.
- The set-up code reads port E once (`MOV.B @R1,R0` at 0xA0000062, R1 = 0xA4000128) and gets 0xFF: the NAND's
  ready bit (0x20) is set. Everything else it does to the on-chip registers is writes (CPG, BSC, SDMR at
  0xFFFFE880, ICR1, port control registers). Read from the reference cputrace.
- `ROM_START( ibara )` (cv1k.cpp): `ibara_u4` goes into a 4 MB region with `ROMREGION_ERASEFF` and is loaded twice
  (`ROM_RELOAD` at 0x200000), so the program ROM is mirrored at 0x200000. `u23` and `u24` are loaded with
  `ROM_LOAD16_WORD_SWAP` into one 8 MB region, `u23` first (`runner/roms.cpp` now does the same).
- Function prologues are dense from ROM offset 0x40000 to 0xC0000; 0xC0000 to 0x140000 and beyond look like data.

## The board, as MAME models it (`src/mame/cave/cv1k.cpp`, `cv1k_v.cpp`, BSD-3-Clause)

- SH7709S at 102.4 MHz, big-endian. 8 MB work RAM at 0x0C000000. Program ROM at 0. NAND I/O at 0x10000000, sound
  chip (YMZ770) at 0x10400000, clock + EEPROM chip (RTC9701) at 0x10C00000, blitter at 0x18000000.
- Screen 320 by 240, shown rotated 270 degrees. In MAME 0.289 the screen has no raw timing (no pixel clock, no
  407 by 262): `set_refresh(HZ_TO_ATTOSECONDS(60.024))` ("measured from ibara PCB rates - 60.024Hz, 262 total
  lines"), `set_vblank_time(0)`, `set_size(512, 512)`, visible area 320 by 240. Read in cv1k.cpp.
- The CPU is MAME's `sh7709s_device` (src/devices/cpu/sh/sh7709s.cpp, a `sh3_base_device`). Its cache and memory
  timing model (`access_penalty`) is called only from the recompiler's generated code, so the reference
  (`-nodrc`) does not have it. Read in sh7709s.cpp.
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
- **Instructions per frame.** The reference executes 1,421,664 instructions in frame 1, 1,421,653 in frame 2 and
  1,421,654 in frame 3 (4,264,971 in frames 1-3; `ibara cputrace scenarios/attract.toml 1 3`, counted lines).
  Frame 1 ends after the `MOV.L @R1+,R0` at 0xA0000092 that starts at cycle 1,705,983; frame 2 ends after the
  `BFS` that starts at cycle 3,411,966, before its delay slot.

### How MAME charges cycles (interpreter, src/devices/cpu/sh, read in sh.cpp and sh4.cpp)

- `sh34_base_device::execute_run` takes one cycle off `icount` per instruction, after the instruction runs. An
  instruction takes more off itself: BF/BT taken 2; BFS/BTS taken, BRA, BRAF, BSR, BSRF, JSR, RTS, RTE 1; JMP 0
  (commented out in MAME); OR #imm,R0 2 (but OR.B #imm,@(R0,GBR) 0); AND.B/XOR.B/TST.B #imm,@(R0,GBR) 2;
  TAS.B 3; LDC.L @Rm+,GBR/VBR/SR 2; STC.L SR/GBR/VBR,@-Rn 1; STC.L Rm_BANK,@-Rn 1; MUL.L, DMULS.L, DMULU.L 1;
  MAC.L, MAC.W 2; SLEEP 2; TRAPA 7. Everything else, loads and stores included, costs 1. No memory wait states.
  So the copy loop costs 6 cycles per 5 instructions and the 73 set-up instructions 75 (one OR #imm).
- A delayed branch and its delay slot are two turns of the loop (`m_delay`), so a frame can end between them.
- `BUSY_LOOP_HACKS` is 0 in 0.289: `BRA $` and `DT`/`BF` loops get no shortcut.
- The CPU clock is 102.4 MHz with no clock divider, 9,765,625,000 attoseconds a cycle exactly.

### Where a frame ends

- The frame-done notification (where the trace's line is taken) fires at the start of vertical blank. With
  `set_refresh(HZ_TO_ATTOSECONDS(60.024))` the period is `attoseconds_t(1e18 / 60.024)` = 16,660,002,665,600,426
  attoseconds, and frame N ends at N times that from power-on: 1,705,984.27 CPU cycles a frame, not the 1,706,188
  the m1 plan gives for 407 x 262 at 6.4 MHz (which would be 1,706,144 in any case).
- MAME's scheduler gives the CPU the whole cycles up to the next timer and the CPU runs while `icount > 0`, keeping
  the cycles it overran. So an instruction runs before the end of frame N exactly when the cycles charged before it
  are below floor(N x period / cycle): 1,705,984 for frame 1, 3,411,968 for frame 2. Other timers in between do
  not change this while nothing else takes cycles from the CPU.
- Verified: the runner (`runner/machine.cpp`, `frame_end_cycle`) ends frames there, its `--cputrace 1 3` output
  equals the reference cputrace's fields for all 4,264,971 instructions, and `m1/boot-copy-to-ram` passes
  (2026-12-18).

## The runner (milestone 0)

- GUESS: work RAM and the picture are all zero at power-on (`runner/machine.cpp`). Not read from MAME's source
  (the session that wrote it could not fetch it). With no CPU the runner's `fb` is the CRC-32 of 320 x 240 x 3 zero
  bytes every frame; case `m0/blank-screen-before-first-picture` (frames 1-537) checks that against the reference.
  That session also could not run the check or `ibara snap`, so frame 538 as the first drawn frame still rests
  only on the measurement above.
- ROM file sizes the runner requires: `ibara_u4` 0x200000, `u2` 0x8400000, `u23` and `u24` 0x400000 each. These
  match MAME 0.289's `ROM_START( ibara )` (read 2026-12-18).
- Work RAM all zero at power-on now also holds for RAM: `m1/boot-copy-to-ram` passes with the 5 MB the copy has not
  reached by frame 3 still zero. Still not read from MAME's source.

## The runner (milestone 1)

- `runner/sh3.cpp` is MAME's SH-3 interpreter (sh.cpp, sh4.cpp) for the integer instructions, with MAME's cycle
  charges; `runner/cv1k_bus.cpp` is cv1k.cpp's memory map; `runner/sh7709s_onchip.cpp` holds the on-chip
  registers the game has touched: FRQCR, WTCNT/WTCSR (writes need the 0x5A/0xA5 key), the BSC registers, SDMR
  writes, ICR0/IPRB/ICR1, the port control registers and port E's data register. All of these only keep what is
  written in MAME 0.289 (sh3comn.cpp), except port E data, which reads the board's port E.
- MAME's `init_ibara` calls `install_speedups(0x022f0, 0xc04a0aa, false)` (cv1k.cpp): a read handler over work
  RAM 0x0C0022F0-0x0C0022F7 that calls `spin_until_time(10 us)` on the CPU when the PC is 0x0C04A0AA or
  0x0C04A0AC, then returns the RAM. It is installed on the address space, so the interpreter (`-nodrc`) has it too.
  That spin changes how many cycles the CPU runs in a frame once the game reaches its idle loop. Not modelled yet:
  the runner reads that RAM as plain memory, and it needs a model of MAME's suspend-until-time in the scheduler.
  Read in cv1k.cpp (2026-12-18); not reached by frame 3.
- MAME's driver asserts IRQ2 with HOLD_LINE at every vertical blank (`set_vblank_int("screen", irq2_line_hold)`),
  so from the end of frame 1 the reference CPU has the request pending while SR.BL masks it. Not modelled yet: the
  runner carries no interrupt request and will miss the interrupt the first time the game unmasks it.
- Not modelled yet: interrupts and exceptions other than TRAPA, floating-point
  instructions (reported once on stderr, then do nothing), and every device. Reads of anything not modelled give 0,
  MAME's value for unmapped space, writes are dropped, and the first accesses are reported on stderr.
- Right after the copy (frame 4) the game touches what is not modelled yet: it reads 0xA4000000 (INTEVT2) and
  0xFFFFFFEC (CCR), writes 0xA4000016 (IPRC), 0xA4000130 (port J data: the blitter), 0x18000000 and 0x18000010
  (the blitter) and 0x10C00002 (the clock/EEPROM chip). Seen from the runner's stderr, 900 frames of
  `scenarios/attract.toml`; from frame 5 the runner's RAM hash no longer changes.
- `--cputrace FIRST LAST FILE` lines are LF-terminated; the reference's are CRLF on Windows. Compare the reference
  cut at its `|` (`cut -d'|' -f1`) with the runner's file.
