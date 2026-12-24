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
  only on the measurement above. Since settled for the picture: the screen's bitmaps and the blitter's video RAM
  are zero at power-on (`bitmap_t::allocate` clears them, src/lib/util/bitmap.cpp), and the game first draws at the
  end of frame 537, which the trace shows at frame 538 (see "Boot to the first picture").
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
  That spin changes how many cycles the CPU runs in a frame once the game reaches its idle loop. Read in cv1k.cpp
  (2026-12-18); modelled since (see "Boot to the first picture"). Not reached by frame 60: the reference cputrace
  has no instruction at 0x0C04A0AA or 0x0C04A0AC in any of frames 33-60, and its instruction count equals the
  runner's in each of those frames (1,367,866 in frame 33, 1,365,158 to 1,365,184 in frames 34-60; `local/`
  scripts that ran `ibara cputrace` one frame at a time, 2026-12-18). Frames 33 and 60 also match instruction by
  instruction.
- MAME's driver asserts IRQ2 with HOLD_LINE at every vertical blank (`set_vblank_int("screen", irq2_line_hold)`),
  so from the end of frame 1 the reference CPU has the request pending while SR.BL masks it. The runner now holds
  it too (`Machine::run_frame` calls `Sh3::hold_irq_line(2)` at the end of each frame); see below.
- Not modelled yet: floating-point instructions (reported once on stderr, then do nothing), the sound chip
  (writes at 0x10400000 are reported and dropped; the game writes 0x10400000/1 before frame 60, and no other
  address of it by frame 900, per the runner's stderr), and device-requested DMA (DMAC RS 2-3, reported). The
  blitter's drawing and the idle-loop speedup are modelled since (see "Boot to the first picture"), and so is the
  sound chip (see "The sound chip"). Reads of
  anything not modelled give 0, MAME's value for unmapped space, writes are dropped, and the first accesses are
  reported on stderr.
- Right after the copy (frame 4) the game reads 0xA4000000 (INTEVT2) and 0xFFFFFFEC (CCR), writes 0xA4000016
  (IPRC), 0xA4000130 (port J data: the blitter's FPGA), 0x18000000 and 0x18000010 (the blitter) and 0x10C00002
  (the clock/EEPROM chip). Seen from the runner's stderr, 900 frames of `scenarios/attract.toml`.

### Boot to the clock read (frames 4-60), as MAME 0.289 models it

Everything here was read in MAME 0.289's source (cv1k.cpp, cv1k_v.cpp, rtc9701.cpp, dirtc.cpp, nandflash.cpp,
sh3comn.cpp, sh4.cpp, sh4tmu.cpp, sh4dmac.cpp, sh.cpp, emu/schedule.cpp) and is verified together by
`m1/boot-devices-to-clock-read` passing (RAM over frames 1-60) and by the runner's `--cputrace 33 33` equalling
the reference cputrace of frame 33 in all 1,367,866 instruction lines (2026-12-18). Frames 1-32 matched before any
of it existed: the game spends frames 4-32 uploading the blitter's FPGA, which does not touch RAM.

- **Blitter FPGA upload (port J, frames 4-33).** The game bit-bangs the configuration through port J data
  (0xA4000130) and polls it in a loop at 0x0C04A3FE until a bit reads 1. cv1k.cpp's `fpga_r` returns 0xFF always;
  `fpga_w` accumulates bits into a firmware checksum (`runner/cv1k_blitter.cpp`). With port J reading 0 the runner
  stayed in that loop forever (the first divergence, frame 33).
- **Port data registers.** PADR-PLDR (0x04000120-0x04000134, every other byte; no port I) all read the board's
  port and write it (sh3comn.cpp `padr_r`..`pldr_r`). cv1k.cpp's port map has readers for C, D, F and L (the
  cv1ks input ports, active low, 0xFF idle), E (NAND ready) and J (the FPGA); the other ports read 0, MAME's
  unmapped value. SCPDR (0x04000136) only keeps what is written. Read in the source; the game reads none of the
  input ports by frame 60 (no report on the runner's stderr before they were mapped).
- **Blitter registers** 0x18000000-0x18000057 (`runner/cv1k_blitter.cpp`): 0x10 reads 0x10 (ready), 0x24 and 0x28
  read 0xFFFFFFFF, 0x50 reads the DIP switches (0 in cv1ks). Up to frame 60 writes are only stored; what an
  execute write does is under "Boot to the first picture".
- **Interrupts (`runner/sh3.cpp`).** MAME's SH-3 interrupt controller: per-source priorities from IPRA/IPRB/IPRC
  (`sh3comn.cpp`), the request list recomputed after LDC SR, LDC.L SR, RTE and TRAPA, and the check made after each
  instruction that is not in a delay slot. IRQ2 (HOLD_LINE) is taken at 0x0C04A0C4 in frame 33, right after the
  game's LDC SR lowers the mask: INTEVT2 = 0x640, the handler at VBR + 0x600, register bank 1, SR.BL set, and the
  hold is dropped when the CPU takes it (`standard_irq_callback`). IRR0 (0xA4000004) writes clear the lines whose
  bits are 0. Without this the runner kept running the main code past that point.
- **TRAPA** stores its code in TRA (0xFFFFFFD0) and EXPEVT = 0x160; the game's trap handler reads EXPEVT. CCR
  (0xFFFFFFEC) and TEA (0xFFFFFFFC) only keep what is written.
- **TMU (`runner/sh7709s_onchip.cpp`).** The peripheral clock is 25.6 MHz, 4 CPU cycles a tick: a channel underflows
  after 4 x divider x (TCNT + 1) cycles, reloads TCOR, sets UNF and requests TUNIn if UNIE. A TCNT read is
  MAME's `(remaining time x 25.6e6) / divider - 1` in doubles, truncated to 32 bits. GUESS: the runner casts
  through int64 so a negative value wraps like MAME's conversion on x86-64.
- **DMAC.** With DE and DME set and RS 4-6 (auto-request), a CHCR or DMAOR write copies the whole block at once;
  SAR/DAR/DMATCR are not written back. An end timer fires 2 x count + 1 cycles later and sets TE, zeroes DMATCR
  and requests DMTEn if IE. Transfer size 16 bytes copies nothing (as in MAME).
- **Scheduler.** Arming an on-chip timer aborts the CPU's timeslice (`emu_timer::adjust` makes it the head), so
  the CPU stops at the instruction after the register write and the timer fires at the floor of its due cycle.
  `Machine::run_frame` fires vblank, the clock chip's 1 Hz tick and the on-chip timers in time order.
- **NAND (`runner/nand_flash.cpp`).** Samsung K9F1G08U0M as cv1k.cpp configures it: READ ID returns EC F1 00 15,
  2048 + 64 byte pages, 65536 pages, 2 column + 2 row address cycles, never busy (port E bit 0x20 always 1). The
  game reads the ID in frame 33 and checks EC F1. Data comes from `u2`.
- **RTC9701 (`runner/rtc9701.cpp`).** A byte written at 0x10C00001 goes to EEPROMOUT (`serial_rtc_eeprom_w`
  offset 1): bit 0 data, bit 1 clock, bit 2 chip select (active low); reads of 0x10C00001 give 0xFE | data bit,
  other offsets read 0. A write at 0x10C00003 is the NAND's chip enable, which MAME ignores; writes at other
  offsets (0x10C00002 among them) only log. MAME calls each line's handler only when the bit
  changes, starting from data 0, clock 0, select 1. The time starts at `IBARA_CLOCK` (`runner/main.cpp`), BCD,
  year modulo 100, weekday 1 = Sunday, and ticks every 102,400,000 CPU cycles. The EEPROM starts all 0xFFFF.
  GUESS: a read with a negative bit position shifts by `(pos - 1) & 31`, which is what x86-64 does with MAME's
  undefined shift.
- GUESS: the 16 MB cache RAM at 0xF0000000 (cv1k.cpp maps it as RAM) is zero at power-on, like work RAM.
- `--cputrace FIRST LAST FILE` lines are LF-terminated; the reference's are CRLF on Windows. Compare the reference
  cut at its `|` (`cut -d'|' -f1`) with the runner's file. The reference's file also has blank lines and lines
  like `   (interrupted at 0C04A0AC, IRQ 2)` where the debugger notes an interrupt; skip them.

### Boot to the first picture (frames 61-560), as MAME 0.289 models it

Read in MAME 0.289's cv1k.cpp, cv1k_v.cpp, cv1k_v.h, cv1k_v_in.ipp, cv1k_v_pixel.ipp, cv1k_v_blit0/1/4/5/8.cpp,
emu/diexec.cpp, emu/schedule.cpp, emu/screen.cpp, emu/video.cpp, lib/util/bitmap.cpp and
frontend/mame/luaengine_mem.cpp. Verified together by `m1/boot-to-picture` passing (RAM and picture over frames
1-560, 2026-12-18); the runner's trace also equals the reference's in both fields over all 900 frames of
`scenarios/attract.toml` (`local/` script comparing the two traces).

- **Blitter (`runner/cv1k_blitter.cpp`).** A write with bit 0 set to register 0x04 runs the operation list at
  register 0x08 from work RAM (words big-endian, address masked to the 8 MB): 0x2xxx uploads ARGB1555 pixels into
  the 8192 x 4096 video RAM as 32-bit pens (bit 29 the opaque bit), 0x1xxx draws a rectangle of video RAM onto
  another with flip, tint and the 64 blend modes, 0xCxxx sets the clip window (the 320 x 240 screen at the clip
  registers 0x40/0x44 with a 32-pixel margin, or the whole video RAM), 0x0xxx and 0xFxxx end the list. MAME runs the
  list on a worker thread from a copy it makes at once, and waits for it before the next list and before drawing
  the screen, so running it at the write gives the same result.
- **Blitter busy time.** The same write sets the busy flag (register 0x10 reads 0 instead of 0x10) and a timer for
  the list's delay in nanoseconds: per upload (16 + 2 x pixels) / 4 x 20 ns, per draw buffi's VRAM-clock formula x
  13 ns on the clipped rectangle, 700 ns per 64 bytes of operations that draw nothing, then + (delay / 63,600) x
  2,160 ns for the video output's line fetches. The timer counts from the CPU's time at the write
  (`attotime::from_nsec`, 64/625 of a cycle per ns, so it can fall between cycles). The game waits on the busy flag:
  with the delay multiplied by 100 the RAM first differs at frame 533. With the delay set to 0 all 900 frames still
  match, so this scenario does not pin the delay's exact value (runner experiments, 2026-12-18).
- **Screen.** `screen_update` copies the video RAM scrolled by registers 0x14/0x18: pixel (x, y) is
  VRAM[(y + scroll_y) & 0xFFF][(x + scroll_x) & 0x1FFF]. The screen draws into one of two bitmaps at each vertical
  blank and `update_quads` then makes the other one current before the frame-done notifiers run, so trace.lua's
  `screen:pixels()` at frame N reads the drawing of frame N-1, while `ibara snap` (`screen:snapshot`, the renderer's
  texture) shows the drawing of frame N. Seen in the traces: with the runner hashing its frame-N drawing, its `fb`
  equalled the reference's at frame N+1 for every frame from 537 to 560; and the reference snapshot of frame 537
  already shows the "NOW LOADING" screen while the reference `fb` of frame 537 is still blank. The game first draws
  at the end of frame 537. The runner's `--snap FRAME FILE` writes the frame-N drawing, to match `ibara snap`.
- **Idle-loop speedup.** The idle loop is at 0x0C04A0A4 (from the ROM's words): `MOV.L @(PC),R2` (R2 =
  0x0C0022F0), `MOV.L @R2,R1`, then `MOV.L @R2,R0; SUB R1,R0; CMP/HI R0,R4; BT/S 0x0C04A0AA; MOV.L @R2,R0`. MAME's
  `pc()` is the interpreter's PC, already past the instruction or the branch target in a delay slot, so the read at
  0x0C04A0A8 (pc 0x0C04A0AA) and the delay-slot read at 0x0C04A0B0 (pc 0x0C04A0AA) spin. `spin_until_time` suspends
  the CPU (eating its cycles: its time moves on to each scheduler target's whole cycles, and it runs nothing),
  aborts its timeslice, and sets a timer 10 us = 1,024 cycles from the scheduler's time; the vertical blank IRQ does
  not wake it (it signals a different trigger). With the speedup modelled, the runner's `--cputrace` of frames 530,
  531 and 532 equals `ibara cputrace` of the same frames (169,157 instructions in frame 530, 1,650,180 in 531-532).
- **The reference trace's own read of RAM.** trace.lua hashes work RAM with `read_range`, which reads it byte by
  byte through the CPU's address space (`space.read_byte`), so the read passes through `speedup_r`. When a frame
  ends with `pc()` at 0x0C04A0AA or 0x0C04A0AC, the CPU is spun for 10 us from the time of vertical blank (or its
  spin is moved to end then). This first happens at the end of frame 529: without it the runner's RAM first
  differed from the reference trace at frame 530 while its instruction trace equalled `ibara cputrace` (whose Lua
  reads no memory) through frame 532; with it all 900 frames match. So **the reference trace's run and `ibara
  cputrace`'s run part ways from frame 530 on** (in frame 530 a TMU interrupt lands 61,895 instructions in, at a
  different place). The runner models the trace's read by default and leaves it out when `--cputrace` is given, so
  its instruction trace can still be compared with `ibara cputrace`.
- GUESS: an upload or draw pixel that would land outside the 8192 x 4096 video RAM altogether is not written
  (`runner/cv1k_blitter.cpp`). MAME writes through a pointer without a bounds check there (undefined behaviour);
  pixels past the end of a row land in the next row in both. Whether the game ever reaches it was not checked.

## The sound chip (milestone 2), as MAME 0.289 models it

Read in MAME 0.289's src/devices/sound/ymz770.cpp/.h, mpeg_audio.cpp/.h, src/mame/cave/cv1k.cpp, src/emu/sound.cpp/.h,
speaker.cpp, machine.cpp and schedule.cpp. Verified together by `m2/sound-coin-start` and `m2/sound-long-play`
passing: all 959,361 and 4,798,081 samples of the reference equal the runner's at offset 0, with RAM and picture
still matching, and m0, m1 and regress still passing (2026-12-18).

- **Wiring (cv1k.cpp).** `YMZ770(config, "ymz770", 16.384_MHz_XTAL).add_route(1, "mono", 1.0)`: only output 1
  (right) reaches the one speaker, with gain 1.0. The chip's divider is 1024, so its stream runs at 16,000 Hz, one
  sample every 6,400 CPU cycles exactly. `map(0x10400000, 0x10400007).w(...)`: write-only (the game reads nothing
  from it, so it cannot change what the game sees). An even offset selects a register, an odd one writes it. Its ROM
  is the "ymz770" region, u23 then u24 (`runner/roms.cpp`). In both scenarios every write the game made was a byte
  (the runner reports a wider one; none was reported).
- **The chip (`runner/ymz770.cpp`, `runner/mpeg_audio.cpp`, adapted as they are).** Registers 0x00 (mute), 0x01
  (main volume), 0x02 (boost, clip limiter); 0x40-0x5F the 8 playback channels (phrase, volume, pan, key on/loop);
  0x80-0xFF the 8 sequencers, which play register/data lists from ROM at 0x400 + 4 x number, one step a sample. A
  phrase (ROM at 4 x number) is AMM, a variant of MPEG layer 2, decoded 1,152 samples a block in doubles by MAME's
  `mpeg_audio` (its quirks kept, such as the second joint-band loop in `build_next_segments` that never runs). Every
  block decoded in both scenarios said 16,000 Hz: the runner reports another rate (MAME would then change the
  stream's rate through a scheduler synchronize, which also stops the CPU's timeslice), and none was reported.
  No phrase of the ROM can reach another rate: a channel's read position is only ever set from the 256-entry phrase
  table, and walking every phrase block by block with `decode_buffer`'s exact bit consumption for AMM (a `local/`
  script reading u23 + u24 and the tables of mpeg_audio.cpp) found 15,926 blocks, every one at 16,000 Hz; 163
  phrases end on the short last block (under 1,152 samples) the format ends a phrase with, the rest are empty
  entries (2026-12-18). So the stream's rate never changes in this game.
- **When samples are made.** `ymz770_device::write` calls `m_stream->update()` before an odd-offset write.
  `sound_stream::update` makes every sample up to and including index floor(time x 16,000) ("we want to include the
  current sample, hence the +1"), where the time is the scheduler's, which while the CPU runs is its local time: in
  the runner the CPU's cycles (`Sh3::now`) over 6,400. The sound manager's periodic update (every 1/50 s) also only
  makes samples, so the output depends only on when each write comes. Measured: making the write's sample
  (cycles + 3,200) / 6,400 instead fails the audio comparison at sample 401,996 (about frame 1508). Moving every
  write one sample earlier only shifts the whole output by one sample, which the comparer's offset search would
  absorb, so the checks pin each write's place within the run, not the sound's absolute start.
- **From the chip to the file (sound.cpp).** `put_int(1, i, mixr, 32768)` stores `float(double(mixr) / 32768)`;
  the speaker's stream adds it times the route's gain (route 1.0, and every stream gain defaults to 1.0) to a zeroed
  float; `output_push` records `std::clamp(int(x * 32768), -32768, 32767)`. So the file holds the chip's right mix
  clamped to 16 bits (exact for |mixr| below 2^24). No resampler is involved: the chip's stream and the speaker's
  both run at the machine's sample rate, 16,000 Hz with `-samplerate 16000`. The master volume and the audio effects
  act only on what goes to the OSD, not on the recording. The runner does the same float steps (`Ymz770::speaker_out`).
- **The WAV file.** `streams_update`, every 1/50 s (320 samples), appends what the speaker stream made since the
  last one; recording starts before the machine runs (`running_machine::run`), so MAME's file starts at power-on
  (sample 0) and ends at the last such update before MAME exits: 959,361 samples (2,998 x 320 + 1) for 3,600 frames,
  4,798,081 for 18,000. The runner's file goes on to the sample the end of the last frame falls in (959,617 for 3,600
  frames). The comparer found offset 0 between the two.
- **The sound in the scenarios.** The reference is all zero up to sample 401,764: the attract sequence is silent. The
  first sound is the coin at sample 401,765 (frame 1507.2). Its samples range from -9,066 to 9,549 over long-play.
- The decoder's arithmetic is in doubles, including a cosine table from the C library's `cos`; the runner is built
  with `/fp:precise` (no fused multiply-adds). MSVC's results equalled MAME's build for every sample of both
  scenarios; that they are bit-equal for every possible input was not shown.

## The program (milestone 3, RoseGarden.exe)

- **ROM set check.** MAME 0.289's `ROM_START( ibara )` (cv1k.cpp, fetched with `ibara mame-source`): `ibara_u4`
  0x200000 bytes CRC-32 d5fb6657, `u2` 0x8400000 55840976, `u23` 0x400000 ee5e585d, `u24` 0x400000 f0aa3cb6. The
  owner's `ibara.zip` holds exactly these (its zip directory, 2026-12-19). The other sets on the board that share
  names or slots, used to name a wrong set: `ibarao_u4` 8e6c155d (ibarao, with ibara's u2/u23/u24), `ibarablk_u4`
  ee1f1f77, `ibarablk_u2` 5e46be44, `u23` a436bb22 and `u24` d11ab6b6 (ibarablk and ibarablka), `ibarablka_u4`
  a9d43839, `ibarablka_u2` 33400d96 (`app/src/romset.cpp`).
- **The EEPROM as NVRAM.** MAME's `rtc9701_device::nvram_read`/`nvram_write` (src/devices/machine/rtc9701.cpp) read
  and write the chip's 256 words as 0x200 bytes as they lie in memory, so little-endian words on x86; cv1k.cpp
  names the device `eeprom`, so MAME's file is `nvram/ibara/eeprom`. The program keeps the same bytes in
  `saves/eeprom.nv` and loads them before the first frame, in place of the factory-fresh 0xFFFF words. Measured:
  with a fresh data folder, the coin-start run (`--selftest`) leaves 234 of the 256 words changed by frame 2400.
- **Sound taken at each frame's end changes nothing.** The program brings the sound chip's stream up to date at the
  end of every frame (`Machine::take_sound`), as MAME's periodic stream updates do; the chip's next write then finds
  its sample already made and makes no more, which gives the same samples as making it at the write
  (`runner/ymz770.h`). The headless runner does not do this, so the reference cases are untouched.
- **The game's on-screen text in work RAM.** The texts the game shows over the picture (the stage name, `CREDIT n`,
  `1P` and `2P` scores, `TOP`) are kept one character per 32-bit word, ASCII in the word's low byte (address + 3,
  big-endian), from about 0x0C21F3B0 on. Seen in RAM dumps of the coin-start inputs (a `local/` build of the
  machine, 2026-12-19): at frame 1950 the words read `PORTTOWN` (stage 1, as the reference picture of frame 1900
  shows), `CREDIT  0`, `1P      0`, `TOP1000000`, `2P      0`; at 2400 `1P   1930`; with no inputs the attract demo
  shows `GARDEN` there instead. The self-test's `coin-start-play` step reads them; their exact address is not relied
  on (it searches work RAM for the stage name).
- **GUESS: the stage name ends at two spaces.** Saving a state at frame 2797 of the self-test's credit (fire held
  from 1900, 2026-12-19) the cells before `CREDIT` read `PORTTOWN  TO PLAY`: 2P's blinking message sits in the cells
  after the name. `find_hud` (app/src/hud.cpp) cuts the name at the first two spaces. A stage whose name holds two
  spaces would be cut short; none is known. At frame 3100 of the same credit no name was found at all, so the
  program keeps the last name it read for the credit's replay.
- **A saved EEPROM changes what the game does.** Booted with the EEPROM a first run left behind (coin-start
  inputs, frames 1-2400), the attract sequence is no longer silent (57,343 non-zero samples before the coin at frame
  1500, against none from a factory-fresh chip) and at frame 2400 the text objects read `PLEASE!` `INSERT COIN` where
  a fresh board shows `CREDIT  0` (`--selftest` on a reused data folder, 2026-12-19). So the self-test runs from a
  fresh chip in its own folder (`selftest-run` inside `--data`).

## The menu's art (the `menu` task, 2026-12-19)

The menus are drawn with the game's own pictures, taken from the player's ROM set at run time and never shipped.

- **Where the pictures are.** Reference pictures (`ibara snap`, the long-play inputs: coin at frame 1500, start at
  1560, fire at 1700) show: frames 560-1150 the loading screen, 1250-1450 the warning card (the sisters'
  silhouettes in a riveted frame), 1530 the title (the logo over a pale rose in a crimson sky, the silhouettes), 1680
  the ship select, 1750 the Rose sisters' group illustration, 1950 stage 1 (Port Town). The pictures are not drawn
  from the NAND each frame: the game uploads them once as textures into the blitter's 8192 x 4096 video RAM, where
  they stay while other screens draw. Dumps of the video RAM (a `local/` build of the headless runner) at frames
  1250, 1530, 1680, 1740, 1750, 1770 and 1800 show every piece below at frame 1770, the pieces identical from 1740
  to 1800 and the title's textures (the band, the sky, the logo) unchanged from 1250 to 1800.
- **How they are cut.** A private `ibara::Machine` (`Machine::video_ram()`, a read-only view added for this) runs on
  a worker thread with a fixed clock (2026-12-18 06:12:00), a factory-fresh EEPROM and the inputs above, to frame
  1770; then each piece is read out of video RAM. A pen is opaque when its bit 29 is set; red, green and blue are 5
  bits each at the top of bits 16-23, 8-15 and 0-7. The textures lie in the board's orientation; turned upright as
  the screen is (ROT270), the picture's pixel (x, y) is `vram[(y0 + x) * 8192 + (x0 + w - 1 - y)]`. The logo's page
  is filled with the opaque colour 0x0000F8 where it has no picture; that colour is dropped. Each piece is checked
  (a minimum share of opaque pixels and at least 32 colours) and its transparent pixels take the colour of their
  opaque neighbours, so it scales without a dark fringe.
- **The pieces** (video RAM x, y, width, height; upright size): the title's sky 528, 1792, 240, 240 (240 x 240); the
  grey-teal band 800, 1792, 56, 240 and its rose emblem 800, 1881, 56, 58; the silhouettes 860, 1803, 83, 220; the
  warning card 1040, 1810, 224, 205; the logo 1393, 1793, 63, 215 and its Latin `IBARA` 1329, 1799, 61, 199 (filler
  0x0000F8); the sisters 288, 2048, 224, 240 (240 x 224); a silver rose 800, 2048, 224, 240. The sisters' texture
  is 261 columns wide (288-548), but its top 37 upright rows (columns 512-548) hold a separate blade; the game
  shows the 224 rows below it (frame 1750: the illustration spans screen rows 48-271).
- **Cost and cache.** The machine runs about 150 frames a second here, so the cut takes some 12 seconds the first
  time; the result is kept in `{data}/ibara/cache/menu-art-<version>.bin` (tied to the set's program and NAND CRCs)
  and read from there at later starts. The menus draw without the art (the title in type, plain colour) until it
  is there.
- **The side panels (the `art-polish` task).** The panels' "Art" setting used to draw a rose of the program's own;
  it is now composed from the cut pieces (`app/src/side_art.cpp`) on a worker thread: the title's sky scaled once,
  the same factor both ways (a cubic B-spline, so the 240 x 240 picture is softened rather than blocky), to cover the
  two panels side by side and the screen's height, so the left panel shows its left part and the right panel the rest,
  the playfield standing in front of it (1920 x 1080 fit: 555 px panels, the sky at 4.625x, the rose's left two thirds
  in the left panel). The silhouettes piece is split at its least-inked column in the middle 40% (column 98 of 220,
  four pixels, where two outlines touch; those go to the figure they adjoin) and each three stand on the screen's foot at a whole-number scale (3x at
  1080 rows). The sky is drawn at 42% of its brightness, less toward the outer edges, the top and the foot; the
  silhouettes at 66%. Measured in the self-test (`display-side-art`, stage 1 at frame ~2440): the panels' mean
  luminance 43 against the playfield's 104, their brightest 1% at 168 against 237. If the cut lacks the sky, the
  stage's silver rose (`metal_rose`) is the backdrop instead; with neither, the panels are plain.
- **Nothing drawn stands in for the art.** Before the art is there the menus' ground is plain colour (a crimson to
  navy gradient with warm light low in the frame; it used to carry a drawn cloud and rose bloom), the side panels are
  plain navy, and the title list's selected entry has no drawn emblem in place of the game's. Type stays: the large
  薔薇 set in Noto where the art will be, and the coming games' cards' 黒 and 桃.

## The game's lettering (the `menu-type` task, 2026-12-19)

- **Where it is.** Whole video-RAM dumps (the headless runner's `--vram FRAME FILE`, added for this: 8192 x 4096
  32-bit pens, little-endian, written at the end of the frame; it reads the machine and changes nothing) of the
  attract run (frames 700, 1350, 3960) and the coin run (1770, 2400) show one page of lettering at video RAM 1536,
  0, 256 x 256, identical from frame 1350 to 3960 and so present at the art cut's frame 1770. It is read upright
  like the other pieces (the `type` piece; art cache version 3).
- **Three complete sets on that page** (upright pixel positions within the page):
  - *Small face*, 8 x 8 px cells, rows of 32 from y 8: every code 0x20-0x7E (ASCII; 0x7F is empty). Grey-white
    capitals and lower case with a 1 px black shadow baked in, slightly slanted. It is the play
    screen's lettering: the HUD's `1P`, the score, `TOP`, `CREDIT`, `2P` and the stage name are this face tinted
    (red, magenta, blue, yellow, white).
  - *Gold numerals*, 16 x 16 px cells from y 32: 0-9 only, slanted, gold with a dark edge (the score's large
    figures).
  - *Large face*, 16 x 16 px cells, rows of 16 from y 80: every code 0x20-0x7E. Chrome-shaded slanted serif
    capitals with swash forms, lower case, full-width lining numerals, no shadow. It is the
    score table's ("Today's Heroes") lettering.
  - In both alphabets four cells hold other signs: `$` is ♪, `@` is ©, `\` is ¥, `~` is an overline.
- **Pictures, not alphabets.** Elsewhere the lettering is pictures of whole words: the item and option labels
  (`PLAYER`, `3WAY`, `BOMB`… near video RAM 2560, 512), and on the page at 3328, 1792 (512 x 256) the "Today's
  Heroes" and "Heroes' Histories" banners in script with their mode subtitles, the rank badges 1st-10th, pink
  numerals 1-19, Japanese phrases, the Cave and AMI logos and 鋳薔薇 / IBARA banners. No complete script alphabet and
  no Japanese alphabet exist; the program uses only the three sets above.
- **How the program sets them.** Integer scales only, nearest-neighbour. Glyphs are spaced by their ink, row by row
  (the faces are slanted, so fixed cells read loose), numerals in equal columns; the small face is set in capitals (its lower case `g` reads as `8` at menu
  sizes), the large one as the text is written, in mixed case (the `copy-pass` task: an abbreviation such as ROM,
  MAME or OK keeps its capitals; set as "Rom" or "Mame" it read as a word). Headings, list entries, values and key hints use them;
  sentences and every Japanese string keep the shipped Noto Sans JP. The self-test's `type-game-glyphs` step checks
  every drawn glyph pixel against the page's.
- **The large face's descenders (the `art-polish` task).** The large face's cells are 16 rows deep and every glyph
  sits whole inside its cell, its small letters standing on row 16 with their tops at row 5 (`a`, `n`, `o`, `u`,
  `x`). The game's own text has no `p`, `q`, `g`, `y` or `j` in it, and in the cells those five stand on the line
  like capitals: `p` and `q` start their bodies at row 1 (`q` with a flag at row 0), `g` its bowl at row 1 under an
  ear at row 0, `y` its arms at rows 2-3, `j` its stem at row 4 under a dot at rows 0-3 (`i`'s stem starts at row 6
  under its dot at rows 1-4). So set, "Play", "Settings" and "Display" read "PlaY", "SettinGs", "DisPlaY". The
  program sets them lower without touching their pixels (`GlyphDrop` in `app/src/games.cpp`): `p`, `q`, `g` 4 rows,
  `y` 3, `j` 2, which brings each body's top to row 5 (`j`'s stem near `i`'s) and hangs the tails 2-4 rows below
  the line. Beside a dropped glyph the row-by-row spacing compares rows where they land, on their own row
  only, keeping the bright ink a pixel apart and letting the shaded edge pixels meet: the usual rule (each row also
  clear of its neighbours) set a dropped `p`'s thin lead-in serif against `s`'s top terminal and left a hole between
  their bodies ("Dis play"); the new rule sets such pairs one pixel closer, and pairs without a dropped glyph keep
  the usual rule. A line of that face is then 20 rows deep; the menus centre the whole depth on a row (so a line keeps its
  place whatever letters it holds; rows elsewhere are deepened where a small window's rounding would bring it within
  3 px of a row's edge) and the title and pause lists' rows are 84 px (6 px clear above the capitals and
  below the tails on the band at 3x). Judged on the self-test's `type-descenders` picture at 3x and 6x: all five
  read as small letters next to their neighbours after the shift; none still reads as a capital. `j` hangs least (2
  rows), as its hook is short; `g`'s ear stands a row above the small letters' tops, as `q`'s flag does.
- **Shipped fonts compared** (a scratch script, `local/research/compare_fonts.py`, not kept; 20 OFL faces from
  google/fonts, italic and bold where they exist: Alegreya, Bitter, Bodoni Moda, Cormorant Garamond, Crimson Pro,
  EB Garamond, Gelasio, Libre Baskerville, Lora, Merriweather, Noto Serif, Noto Serif Display, Playfair Display,
  Shippori Mincho, Sorts Mill Goudy, Source Serif 4, Spectral, Zen Antique). Each was rendered at the game's cell
  size and measured for slant, width, numeral width, ink weight, stem width and serif spread, and compared glyph by
  glyph (overlap of ink, IoU). The large face measures slant 9.0°, width 0.92 of cap height, numeral width 0.91,
  weight 0.50, stem 0.19, serif 1.62. The best shape overlap was 0.58 (Alegreya, Bitter, Crimson Pro); Source
  Serif 4 0.55, Noto Serif Display 0.43. Every candidate's numerals are 0.53-0.79 of cap height wide against the
  game's 0.91, and none has the swash capitals. The small face's best overlap was 0.61 (Alegreya, Spectral
  ExtraBold, Noto Serif); its slant cannot be measured reliably at 8 px. **No shipped face is a close match**, so
  none was added: the game's own glyphs carry the lettering where they cover it, and running text stays in the
  quiet Noto Sans JP.
- **The pause menu's stage and score.** At the self-test's pause (frame 2402, coin-start inputs) the HUD's text
  words in work RAM read `PORTTOWN | CREDIT 0 |1P 2140|TOP1000000|2P 0` (observed). `find_hud` finds `TOP` and its
  digits, `1P` before it, `CREDIT` before that, and takes the stage name as the nearest run of three or more
  capitals before `CREDIT`; it does not know an address.

## The data folder and the menus (the `menu` task)

- **Per game.** Each game keeps its files in `{data}/<game id>/` (`saves`, `states`, `replays`, `screenshots`,
  `cache`); `settings.toml` is shared at `{data}/`. A `saves/eeprom.nv` left by the first versions is moved to
  `ibara/saves/eeprom.nv` at start (left alone if that exists).
- **Telling the sets apart.** Ibara Kuro Black Label (`ibarablk`: `ibarablk_u4` ee1f1f77, `ibarablk_u2` 5e46be44,
  `u23` a436bb22, `u24` d11ab6b6) and Pink Sweets (`pinkswts`: `pinkswts_u4` 5d812c9e, `pinkswts_u2` a2fa5363, `u23`
  4b82d250, `u24` e93f0627) run on the same board (MAME 0.289 cv1k.cpp; both use `init_pinkswts`, whose idle-loop
  speedup watches RAM 0x02310 at PC 0x0c05176a, where Ibara's `init_ibara` watches 0x022f0 at 0x0c04a0aa). A zip
  is matched by CRC and size, a folder by file names and sizes; the game with most matching files wins, Ibara on a
  tie.
- **SDL drops a pad's presses when the window has no focus** (`SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS`, off by
  default): the state does not change either. The self-test's window is hidden, so it sets the hint for its virtual
  pad.

## Controls (the `controls` task, 2026-12-19)

- **Free play is the program's, not the board's.** With it on, a Start press with nothing else going on drives the
  coin line (port C bit 2, active low) for 6 frames, then Start (bit 4) for 6 frames from frame +30; the player's own
  Start is held off meanwhile. GUESS: 6 frames down and a 30-frame gap are long enough for the game's coin and start
  debouncing; measured in the self-test (`free-play-start`): from a saved EEPROM the credit begins and stage 1
  (PORTTOWN) starts. The game's own coin settings are untouched.
- **Rapid fire** toggles the bound button every 60/(2 x rate) frames of the board's 60 Hz while held (down the first
  half of each period); the rates offered are 5, 6, 8, 10, 12, 15, 20 and 30 a second (30 = every other frame). It is
  the program's, applied to the input ports; the board knows nothing of it.
- **The HUD's CREDIT text** is absent once the game has a saved EEPROM from an earlier run in some states (the second
  self-test start shows "INSERT COIN PLEASE!" in its place), so `free-play-start` reads the stage name and score
  rather than the credit count.
- **Fast forward** runs the board 3 frames a loop with the sound dropped (no samples queued), as the self-test's
  `fast-forward` step measures.
- **Pads** are given to players in order of connection; a pad's GUID chosen by Swap is kept in `settings.toml`
  (`pad_p1`, `pad_p2`) and wins its slot when it comes back. A third pad waits until a slot is free. Pulling out a
  player's pad in play pauses the game. Bindings are per Ibara only (no per-game overrides yet: the program runs one
  game).

## The launcher (the `launcher-polish` task, 2026-12-19)

- **Idle menus: measured.** The title menu, the art shown, nothing pressed for ten seconds, CPU time of the whole
  process (all threads, user and kernel, `GetProcessTimes`), release build, the self-test's hidden window on this
  Windows 11 PC (`ROSEGARDEN_MEASURE_IDLE=1 RoseGarden.exe --selftest ...`, in the third start before
  `idle-redraw`):
  - before (the loop as it was: every loop drawn, the board running its attract behind the menu, paced to a 60 Hz
    display as vsync paced it): **2.05 s of CPU, 602 frames drawn**;
  - after (a frame is drawn only for 1.3 s after an input or while something moves; otherwise the loop sleeps in
    `SDL_WaitEventTimeout`, waking every 250 ms): **0.09 s of CPU, 0 frames drawn**.
  The self-test's `idle-redraw` checks the after case every run: over three idle seconds 0 frames drawn and 14 loops.
- **The board behind the menus stops at `coin_ready_frame + 60`** (frame 1560 for Ibara) and waits there for Play;
  under the pause menu it stops as before. The frame is a second past the one the game takes a coin by (games.h), so
  Play, free play and the self-test's coin steps find it ready (`free-play-start`, `idle-redraw` pass).
- **MAME's scores file** is `nvram/<set>/eeprom`, the same 512 bytes as the program's `<game>/saves/eeprom.nv` (see
  "The EEPROM as NVRAM" above): import and export copy the bytes unchanged and refuse any other size. The replaced
  `eeprom.nv` is kept beside it as `eeprom.nv.<yyyymmdd-hhmmss>.bak`; a running board is started again from the
  imported bytes (otherwise its own EEPROM would be written over them when it ends).
- **The update check** asks `https://api.github.com/repos/dodontommy/rose-garden/releases/latest` once, with WinHTTP
  (a Windows system library), User-Agent `RoseGarden/<version>` and no other header of the user's; timeouts of 5 s (8 s for the answer), an
  answer of at most 1 MB, only `tag_name` read (a leading `v` dropped, compared number by number). The release page
  opened is `https://github.com/dodontommy/rose-garden/releases/tag/<tag>`, built from the tag rather than taken
  from the answer. Not asked under `--selftest` or when `RECOMPLAUNCHER_DATA` is set.
- **Language files.** `lang/<code>.toml` beside the program, then `lang/` in the data folder (a later file of the same
  code wins); `language_name` names it in the System page. Auto takes the first of SDL's preferred locales that has a
  file, else English. A key a file lacks is shown in English.

## Ibara Kuro Black Label (the `blk-port` task, 2026-12-19)

- **What MAME 0.289 does differently for `ibarablk`** (cv1k.cpp, read 2026-12-19): only the ROM files and the init
  function. `ROM_START( ibarablk )` loads `ibarablk_u4` (program, 2 MB, word-swapped, mirrored at 0x200000),
  `ibarablk_u2` (NAND, 0x8400000) and `u23`/`u24` (sound, word-swapped), the same regions, sizes and loaders as
  `ibara`. `GAME( 2006, ibarablk, ..., cv1k, cv1ks, cv1k_state, init_pinkswts, ROT270, ...)`: the same machine
  config, input ports (cv1ks) and rotation as `ibara`; `init_pinkswts` is `install_speedups(0x02310, 0xc05176a,
  false)` where `init_ibara` is `install_speedups(0x022f0, 0xc04a0aa, false)`. So the speedup's read handler covers
  work RAM 0x0C002310-0x0C002317 and spins at PC 0x0C05176A or 0x0C05176C, and the recompiler's PC flush is at
  0x0C05176C. Pink Sweets and ibarablka use the same init. A comment above `serial_rtc_eeprom_r` says ibarablk draws
  the clock chip's time in its first attract demo (the reference pins the clock, so the runner's must equal it).
- **The runner's game descriptor** (`runner/game.h`, `game.cpp`) holds exactly those: the set name, the four file
  names and the idle RAM offset and PC. `Roms` names its game (`Roms::load(dir, game)`, Ibara by default), the
  machine passes it to the bus, and the headless runner takes `--game ibarablk` (default `ibara`).
- **The idle loop is reached.** The runner's `--cputrace 700 700` of blk-attract has the idle loop at 0x0C051764
  (`R2` = 0x0C002310 at 0x0C05176A, 2,726 instructions at 0x0C05176A/C) and only 290,930 instructions in that frame,
  the rest spun. Its code is not at ROM offset 0x51764 (Ibara's is at its ROM offset 0x4A0A4), so this game's RAM image
  is not a plain copy of the ROM at the same offset there; not looked into further.
- **No hardware use Ibara did not already exercise.** Over blk-attract (3600 frames), blk-coin-start (3600, also with
  `--cpu-timing cache`) and blk-long-play (18000) the runner reported nothing on stderr: no unmodelled address,
  on-chip register, port, instruction or DMA request, no sound phrase at a rate other than 16,000 Hz and no
  wider-than-byte sound chip write (all of which it reports, see above). Long-play Ibara is just as quiet. With only
  the descriptor added, `checks/blk.toml` passes: blk-attract (RAM and picture, 3600 frames), blk-coin-start and
  blk-long-play (RAM, picture and sound, 3600 and 18000 frames) equal MAME's interpreter, and blk-pace-attract
  keeps pace with MAME's recompiler within 4 frames under the same cache timing model, no per-game numbers
  (`uv run ibara check checks/blk.toml`, 2026-12-19).

## Ibara Kuro Black Label in the program (the `blk-app` task, 2026-12-20)

- **Its art in video RAM.** Dumps of the headless runner's video RAM (`--vram`) with the blk-coin-start inputs
  (coin 1500, start 1560, fire 1700 and 1800: its ship select takes the ship, then a custom type A-D) at frames 1350,
  1530, 1770, 1900, 1950 and 2000. The title's textures lie in Ibara's rows (y 1792) at other columns and are the
  same from 1530 to 2000: the sky (a pale sepia sky round a white-haired figure in red roses, the sisters at its
  foot) 272, 1792, 240 x 240; the strip under it that the title shows below the sky 688, 1792, 80 x 240 (not used);
  a silver band 551, 1792, 44 x 240 with a violet rose emblem at 551, 1863, 44 x 44; the sisters' silhouettes 604,
  1803, 83 x 220 (pale blue, pink roses); the warning card 784, 1792, 240 x 240, whose blue mesh border fills its top
  17 upright rows and 18 columns each side, cut inside it as 784, 1810, 223 x 205; the logo 鋳薔薇黒 with I BA RA and
  ブラックレーベル in one piece 1128, 1792, 67 x 213 (filler 0x0000F8). There is no separate Latin logo. The group
  illustration and the silver rose are at Ibara's places (288, 2048 and 800, 2048) but only from about frame 1950
  (at 1770-1900 other textures are there), so the cut is taken at frame 1980. The lettering page at 1536, 0 holds
  the same three alphabets as Ibara's, pixel for pixel (compared upright: small face, numerals and large face
  identical), so the faces use Ibara's cell table, cut from Black Label's own set.
- **Its colours.** The logo's violet (most common saturated pen 0x602890, outline magenta) gives the card's accent,
  0x9b59c9; its ground is near black, 0x120e18. The menus' shared palette (crimson, navy, cream, gold, the grey-teal
  band) is unchanged.
- **The machine it runs.** The program made every set's `ibara::Roms` as Ibara's (the default game argument), so a
  Black Label set would have run with Ibara's idle-loop speedup. It now names the runner's game for the set
  (`ibara::find_game(mame_set)`), as the headless runner does.
- **A set offered to the other game's card.** `read_rom_set(path, want)` checks the set as `want`'s, file by file;
  when the files match another game better, a first problem for the set as a whole names it ("That is the ROM set
  for Ibara (MAME ibara). Ibara Kuro Black Label needs the MAME ibarablk set."). Ibara's zip offered to Black
  Label's card gives: ibarablk_u4 missing with ibara_u4 from Ibara in its place, ibarablk_u2 missing, u23 and u24
  from Ibara.
- **Its play screen's text.** Read from work RAM dumps of a credit (coin, start, ship and type, fire held) at +100 to
  +800 frames from the coin: one character per word, in the words' byte 3. Nothing during the ship select; from the
  stage on, one text of 30 cells, the 1P score (9 cells, right-aligned), the high score (10) and a message (11 cells:
  `INSERT COIN`, ` 1 CREDIT `, `  TO PLAY  ` or blank, in turn), then `||`, then ` PLAYER-1 `, `|HIGH-CAV ` (the high
  score's name) and `CREDIT  0` or the message's second line (`PLEASE!`, `1 COIN`, `1 CREDIT`). There is no stage
  name among them, unlike Ibara's PORTTOWN; `$Bonds of Steel` showed once just before it at +800 and is gone by +900
  (not taken as the stage: what it names is not known). `find_hud` reads the score and the high score from that line
  (the pause menu, the states' and replays' scores); Black Label's stage is left empty.
- **Going from one game to the other.** A card whose game has a set remembered but is not running says Ready and
  shows its own card art from its art cache ({data}/<id>/cache). A ready card whose game never ran gets its art cut
  while the game select is shown: its set read and its start-up run on a worker, one game at a time, into the same
  cache (Ibara's took a few seconds in the self-test); a set that does not read leaves the card plain. Chosen, its set is checked
  again on the game data panel and the game starts at its title menu (the one running stops first, its credit and
  scores kept). A card with no set has no Game data button (its "No ROM set" needed the row; Enter opens the panel).
- **The launcher manifest is unchanged.** RecompLauncher's schema allows `"optional": true` on an input, but
  `recomplauncher.json` already lists Black Label as a game of its own with its own input `rom-ibarablk` (the
  `packaging` task), and Easy Setup for a game needs a required input of role game (findings above, "Easy Setup for
  each game"): marked optional, Black Label's tile would have no Easy Setup. Ibara's tile still asks only for
  `rom-ibara`.
- **Gadgets** for it: "Gadgets for Black Label and Pink Sweets" below.

## Pink Sweets: Ibara Sorekara (the `pink-port` task, 2026-12-20)

- **What MAME 0.289 does differently for `pinkswts`** (cv1k.cpp, read 2026-12-20): again only the ROM files and the
  init function. `ROM_START( pinkswts )` loads `pinkswts_u4` (program, 2 MB, word-swapped, mirrored at 0x200000),
  `pinkswts_u2` (NAND, 0x8400000) and `u23`/`u24` (sound, word-swapped), the same regions, sizes and loaders as
  `ibara` and `ibarablk`. `GAME( 2006, pinkswts, 0, cv1k, cv1ks, cv1k_state, init_pinkswts, ROT270, ...)`: the
  same machine config (`cv1k`, not `cv1k_d`), input ports (cv1ks) and rotation as the other two, and the same init
  as `ibarablk` (`install_speedups(0x02310, 0xc05176a, false)`). So the descriptor structure holds it unchanged:
  `runner/game.cpp` has a third entry and nothing else in the runner names a game.
- **The idle loop is reached at the same PC as ibarablk's.** The runner's `--cputrace 700 700` of pink-attract
  starts at 0x0C05176A with `R2` = 0x0C002310, has 1,514-1,515 instructions at each of 0x0C05176A-0x0C051770 and
  140,125 instructions in that frame (local scratch script over the runner's cputrace, 2026-12-20).
- **No hardware use the other two games did not already exercise.** Over pink-attract (3600 frames, interpreter and
  `--cpu-timing cache`), pink-coin-start (3600, cache) and pink-long-play (18000) the runner wrote nothing to stderr,
  so it met no unmodelled address, on-chip register, port, instruction or DMA request, no sound phrase at a rate
  other than 16,000 Hz and no wider-than-byte sound chip write. Nothing new needed modelling. With only the
  descriptor added, `checks/pink.toml` passes: pink-attract (RAM and picture), pink-coin-start and pink-long-play
  (RAM, picture and sound) equal MAME's interpreter, and pink-pace-attract keeps pace with MAME's recompiler within
  4 frames under the same cache timing model, no per-game numbers (`uv run ibara check checks/pink.toml`,
  2026-12-20).

## Pink Sweets in the program (the `pink-app` task, 2026-12-20)

- **Its art in video RAM.** Dumps of the headless runner's video RAM (`--vram`) of pink-attract (no inputs) at
  frames 1950, 2200, 2300, 2500 and 3000, and pictures (`--snap`) of pink-attract and pink-coin-start. The attract
  sequence: the Cave logo (1530-1650), AMI (1700-1800), the characters' profiles (1900-2100), the title (2200-2600:
  the logo ピンクスウィーツ over pale pink roses, an old man and the twins in pink), then the demo (2800 on). With a
  coin at 1500 the title is never shown (an illustration, then how to play 1600-1700, the character select at 1750,
  the stage, ROSEBASE, from about 2100). So the cut runs the attract with no presses to frame 2300. Pieces (x, y, w,
  h, board orientation): the roses 3328-3583 x 1024-1263, cut as its middle 240 columns 3336, 1024, 240 x 240 (`sky`);
  the logo with PinkSweets above and 〜鋳薔薇それから〜 under it 772, 18, 56 x 197 (its top flourish is a separate
  texture at 839, 0, not taken); the profiles' round "Rosy Future" emblem 897, 130, 78 x 60; twelve 128 x 128
  character portraits at 4096-4863 x 1536-1791, the twins' at 4096, 1536 and 4096, 1664 (`card`: the first); the
  title's twin with her wand, whole, 3840, 1024, 256 x 184 (`sisters`; the other twin's boots are packed apart from
  her figure, so she is not used); the how-to-play screen's silver rose on a pink banner 4936, 1282, 80 x 60
  (`metal_rose`). The sky, emblem, portraits, twin, banner and lettering are pixel for pixel the same at 2200, 2300 and
  2500. The logo's pens change from frame to frame (about 7,500 of its 11,000 differ between 2200, 2300 and 2500,
  the picture looking the same): it shimmers; the cut takes it as frame 2300 has it. No silhouettes like Ibara's
  sisters exist (the white figures in video RAM are masks of the character art), so Pink Sweets has none: the side
  panels show its roses alone, and where a page shows the silhouettes (Settings' System tab, About) it shows its
  emblem.
- **Its lettering.** The page at video RAM 2048, 0 (256 x 256, the same at 2200-3000) holds Ibara's small face and
  large face cell for cell (compared upright with Ibara's page at 1536, 0 at frame 1770: the only differing cell in
  either is code 0x7F, empty in Ibara's, a star in Pink Sweets'). Where Ibara keeps its gold numerals (upright rows
  32-80) Pink Sweets keeps a third, middle-sized alphabet; the program does not use it, so Pink Sweets has no
  `kNumerals` face. Where a page sets numbers in the numerals (the guide's step numbers, the slots' and replays'
  scores) a game without them uses its own large face (`Ui::face_for`), not the shipped font.
- **Its small pictures on Settings.** The metal rose (80 x 60) and the emblem (78 x 60) would fill Settings' picture
  room at about 7x. A picture there is now held to a longer side of 480 px at 1080 rows, one shorter than 120 px
  counted as 120 (so 4x); Ibara's 220-240 px pieces stand at 2x as before. `pink-title-menu` visits Sound and System
  and finds each piece drawn at no more than 4x.
- **Its colours.** Counted on the cut pieces: the logo's deep pink 0xc81060 and bright pink 0xf8a0d0 (its most common
  saturated pens), white 0xf8f8f8, gold 0xf0c000 (PinkSweets), the subtitle's blue-grey 0x6898a8; the roses pale pink
  0xe8d8d8; the twin's mauve 0xa85888. The menus now take every colour from a palette of roles (`app/src/palette.h`)
  filled per game; Ibara and Black Label keep Ibara's (the values unchanged), Pink Sweets fills them with its deep and
  bright pinks, white words, a pink band for titles and the selected entry, and berry-plum grounds where Ibara has
  navy. The palette is the game running's, so the game select, a game data panel and every menu follow the game being
  shown; the self-test checks the title list's band is pink for Pink Sweets and grey-teal again once the program has
  gone over to Ibara.
- **Its play screen's text.** Work RAM (`--ram`) of pink-coin-start at frames 2300-3000, every 100: the texts read
  as Ibara's (`1P`, `TOP`, `2P` with their numbers), but the stage name and 2P's blinking message share one text of
  19 cells, the name in the first 8 and the message in the last 11 with no gap where the message fills them:
  `ROSEBASE 1 CREDIT  `, `ROSEBASE  TO PLAY  `, `ROSEBASEINSERT COIN`, `ROSEBASE           `; then a text of 2P's
  second line (`1 COIN`, `1 CREDIT`, `PLEASE!`, `CREDIT  0`). Ibara's rule (the name ends at two spaces) misses the
  first and third, so `find_hud` falls back to the 19-cell text's first 8 cells. GUESS: every stage's name fits those
  8 cells (only ROSEBASE was seen in play; OCEAN in the attract demo).
- **The game select with three real cards** (as it was; changed since, "The game select's cards" below). Pink Sweets' card picture is a 128 x 128 portrait where the other two
  have the 205 x 224 warning card: at 1920 x 1080 they show at 3x and 2x (384 and 410 px wide), at 1280 x 720 at 2x
  and 1x (256 x 256 and 205 x 224, the card's picture area being 273 x 299). Each picture used to stand centred in
  its area on a box of its game's ground colour, so at 1280 x 720 Ibara's navy box framed a picture smaller than
  Pink Sweets' and the tops did not line up. Now each picture stands at its area's top, centred across it, with its
  ground only under the picture, and every card's picture area is as deep as the deepest picture shown (the cards
  shorten by the rest, 43 px at 1280 x 720, and the row stays centred in the room), so no card keeps an empty band
  between its picture and its title. A title rising into the picture fades the picture's foot only, never the card
  round it. The self-test's `three-games-select` measures the cards drawn at both sizes: three of one size, the row
  centred (207 px either side at 1920, 138 at 1280, gaps 48 and 32-33 px), all between the heading and the key line,
  every word inside its card; and the pictures found on screen: their tops in line, the shortest at least 3/4 of the
  tallest, and no picture's foot more than 100 px (at 1080 rows) above its card's title.
- **Gadgets** for it: "Gadgets for Black Label and Pink Sweets" below.

## The CPU's cache timing (the `cpu-timing` task, 2026-12-19)

`--cpu-timing cache` (headless runner) and `Machine::set_cpu_timing(CpuTiming::cache)` (the program) count the CPU's
time as MAME 0.289's SH-3 recompiler does; without them nothing changes (regress, m1, m2 pass). The instructions still
run as the interpreter runs them; only when they run moves. Read in sh7709s.cpp, sh.cpp, sh4.cpp, sh_fe.cpp,
sh4fe.cpp, drcfe.ipp and cv1k.cpp (`runner/sh3.cpp` `run_until_cache`, `runner/sh7709s_cache.*`,
`runner/sh_drc_code.*`).

- **Base cost.** Each instruction costs its front end's `desc.cycles` (sh_fe.cpp: 1; BRA, BSR, BRAF, RTS, BT/S, BF/S,
  MUL.L, MULU/MULS.W, DMULU/DMULS.L, STC.L SR 2; BT, BF, MAC.L, MAC.W, LDC.L @Rm+,SR, SLEEP 3; TAS.B, RTE 4;
  TRAPA 8; JMP, JSR, BSRF 1). The generated code adds them up at compile time (`compiler.cycles`, MAPVAR_CYCLES) and
  takes the sum off `icount` only in `generate_update_cycles` (sh4.cpp), stopping the CPU (out_of_cycles, the next PC
  stored) when `icount` went negative. It is called after each memory-accessing instruction outside a delay slot,
  after MOV.W/MOV.L @(disp,PC) (folded to constants under SH2DRC_FASTEST_OPTIONS, which cv1k.cpp's
  `install_speedups` sets: no access, no penalty), after a taken branch's delay slot, at LDC.L @Rm+,SR, at SLEEP and
  at every sequence end. A delay slot is compiled into its branch, so the CPU never stops between them.
- **Cycles the generated code never takes off** (all follow from the sum being a compile-time count):
  - BT, BF, BT/S, BF/S not taken: the subtraction is on the taken path (sh.cpp `generate_group_8` cases 9, 11, 13,
    15), but `generate_update_cycles` zeroes `compiler.cycles` for the code written after it, so the path not taken
    loses everything gathered since the last subtraction, the branch's own 3 (or 2) included.
  - With `compiler.checkints` (LDC Rm,SR, LDC.L @Rm+,SR, RTE) `generate_update_cycles` emits `mov [pc]; callc
    CHECKIRQ; hashjmp [pc]` before its subtraction, which is then never reached.
  - TRAPA (sh4.cpp `generate_group_12_TRAPA`) jumps to the vector without a subtraction.
  - SLEEP (sh.cpp `generate_group_0` case 0x1b) with sleep mode 2 goes on along a path the other one zeroed. The other
    path sets sleep mode 1, subtracts, and goes on to the next instruction: the recompiled SLEEP does not repeat
    itself as the interpreter's does (it stops the CPU, to come back to the SLEEP, only when `icount` went negative).
  - Measured (temporary counters) in the busy attract-demo frames 3152-3165, per frame where the CPU never idled:
    0.78-0.91 M instructions, 0.78-0.92 M base cycles taken off, 0.10-0.12 M lost this way, 0.58-0.87 M cycles of
    memory penalties (below; about 0.13-0.34 M of them for uncached accesses at 0xA0000000-0xBFFFFFFF), 1.5-1.8 K
    of instruction-fetch penalties.
- **C functions.** Where the generated code calls the interpreter's body (`UML_CALLC cfunc_*`: MAC.L, MAC.W, RTE,
  TRAPA, LDC Rm,SR, LDC.L @Rm+,SR, SHAD, SHLD, DIV1, ADDV, SUBV, the banked and SSR/SPC/SGR/DBR/FPU forms), that body's
  own `icount -=` still applies: MAC.L, MAC.W, LDC.L @Rm+,SR 2; RTE 1; STC.L Rm_BANK,@-Rn 1; TRAPA 7. Its memory
  accesses go through the interpreter's `read_*`/`write_*`, so they pay no penalty; it leaves its opcode in `arg0`.
- **Memory penalties** (sh7709s.cpp, ported unchanged in `sh7709s_cache.cpp`): the generated accessors call
  `access_penalty(arg0)` after every access; an address at 0xE0000000 or above jumps past the store to `arg0`, so an
  on-chip register access is charged for whatever `arg0` last held (the previous address, or an opcode). Every
  instruction of groups 0, 4 and 15 first calls `drc_update_icache`: one tick of the write-back/precharge counters,
  then `access_penalty(m_sh2_state->pc)` — the PC as the generated code last stored it (the entry point, the nocode and
  out_of_cycles handlers, interrupt checks, TRAPA, RTE, an unimplemented opcode, and cv1k.cpp's pc flush at
  0x0C04A0AC), not the instruction's own. The bus timings come from BCR2, WCR1, WCR2 and MCR as the game writes them.
  CCR's CF bit empties the cache and is not stored (`ccr_w`), and 0xF0000000-0xF0FFFFFF is the cache's address array
  (the SH7709S's internal map is built last, so it wins over cv1k.cpp's RAM there; src/emu/addrmap.cpp); a flush of a
  dirty line costs its write-back at once. Both only with the mode: the interpreter-matched runner keeps CCR and the
  RAM as before.
  - GUESS: the address array index past way 3 (MAME indexes past its 16 KB array, undefined behaviour) reads 0 and
    writes nothing. The game was not seen to use such an index.
- **Blocks** (`sh_drc_code.cpp`). A jump to a PC with no code (the hash table has only sequence heads) goes to the
  nocode handler: the PC is stored, the block there compiled, and the entry point runs again (an interrupt check,
  then the jump). A block is what drcfe.ipp describes: the code walked from the PC and from every branch target
  within 64 bytes back and 256 forward, each walk ending at BRA, BSR, BRAF, BSRF, JMP, JSR, RTS, RTE, TRAPA, LDC SR or
  LDC.L SR; its sequences end at those, before a branch target, before a gap and after 64 instructions. A sequence
  head another block already compiled becomes a jump there. A head in RAM checks its first opcode
  (generate_checksum_block, loose verify) and goes to the nocode handler if it changed. Interrupts are looked for
  only at the entry point (each timeslice, each compile) and the checkints above. The runner follows the instructions
  through the compiled sequences; that its place there always matched the PC was checked over attract-demo's frames
  1-3165 (counted while measuring, 0 mismatches).
  - Not modelled: MAME flushes the whole code cache when its 32 MB fill up (code_compile_block's abort_compilation);
    when that happens depends on the size of the x86 code generated, which the runner does not produce. Nor does
    the runner follow the recompiler's own order inside RTE (the delay slot runs before `cfunc_RTE`): the
    instructions keep the interpreter's results.
- **Verified** against MAME's recompiler (`oracle.reference(drc=True)`, `-video none`) on scenarios/attract-demo.toml,
  9000 frames, `uv run ibara check checks/m4.toml` (pace-attract-demo passes):
  - before (the interpreter-timed runner): 4519 of 6008 recompiler pictures found; lag (frame, lag) where it changes:
    (1, 0), (600, -62), (3221, -124), (3228, -125) ... (3260, -129), (3818, -130) ... (3832, -136), (5371, -137),
    (5379, -138), (5429, -139), (8849, -140), (8852, -141), (8855, -142). Repeated pictures per 1800 frames:
    1011, 23, 557, 544, 13 (recompiler: 1068, 95, 566, 535, 26).
  - a first model that took the not-taken branches' cycles off: 5515 found, the runner too slow in busy scenes,
    worst (8861, +57): (604, 2), (2402, 3) ... (3106, 20), (3126, 30), (3836, 34), (5443, 47), (6476, 52),
    (8861, 57).
  - after: 5906 of 6008 found, every one at the recompiler's frame (lag 0 throughout); repeated pictures per 1800
    frames 1068, 95, 566, 535, 26, the recompiler's exactly. The picture hash equals the recompiler's on 8898 of 9000
    frames; the other 102 are in 7 runs in frames 604-1209, the NAND loading screen's progress grid. The RAM hash
    differs from frame 96 on.
- **Long play** (scenarios/long-play.toml, 18000 frames), pictures repeated from the frame before, per 1800 frames:
  - interpreter timing: 819, 0, 537, 20, 557, 740, 83, 556, 823, 27 (4162);
  - cache timing: 820, 9, 590, 65, 495, 557, 178, 398, 840, 258 (4210);
  - MAME's recompiler: 820, 9, 590, 65, 495, 557, 178, 398, 840, 258 (4210), the cache timing's exactly. 12067 of
    its 12169 pictures found, all at its frame (lag 0); the picture hash equals it on 17898 of 18000 frames, the
    other 102 the same NAND loading frames as in attract-demo (the recompiler's trace from `oracle.reference(sc,
    drc=True)`, compared as check.py's pace comparison compares).
  The inputs are at fixed frames, so where the two timings put the game differently the play itself differs.

## The release and RecompLauncher's pack (the `packaging` task, 2026-12-20)

Read: github.com/elripalda/RecompLauncher at commit 39e0b4fd68296cee0b7ff27b816951c43bff386c, `docs/DEVELOPERS.md`,
`docs/SETUP-INPUTS.md`, `docs/ADD-SUPPORT.md`, `docs/easy-setup-cases.json`, `docs/recomplauncher.schema.json`
(draft-07). Where they differ from docs/spec/launcher.md or the task's text, the docs were followed:

- **A file goes with its flag, in one argument.** SETUP-INPUTS.md: "put the flag and token in the same argument";
  an argument naming an input that is not chosen is left out whole, and "when one game of several is played, the
  other games' inputs ... are left out". So the arguments are `--play=<id>` (a game's `args`) and
  `--rom=<id>={input:rom-<id>}` (in `start.args` since the `select-polish` task, below), not `--play <id> --rom ...`
  as launcher.md writes them; the program takes `--option=value` as well as
  `--option value` for every option.
- **Never update when `RECOMPLAUNCHER=1`.** The launcher sets `RECOMPLAUNCHER=1` for every program it starts and
  `RECOMPLAUNCHER_DATA` only for one with a manifest. The program skipped its update check for `RECOMPLAUNCHER_DATA`
  alone; it now skips it for either.
- **`{data}` is `{install}/recompdata`**, made by the launcher before the program starts and also passed as
  `RECOMPLAUNCHER_DATA` (through Proton as `Z:\...`). `start.args` keeps `--data {data}` (two arguments are fine for
  a value that is always there).
- **Saves per game.** Each game lists `{data}/<id>/saves` (where `eeprom_path` puts its EEPROM) and
  `{data}/<id>/replays`; the top-level `saves` names what the three share, `{data}/settings.toml` (both since the
  `select-polish` task, below). The docs forbid "copying old files over on first start"
  after a move; `carry_over_legacy_saves` (data_dir.cpp) moves a pre-release `{data}/saves/eeprom.nv` inside the data
  folder. No release ever had that layout, so it concerns no player; left as it is (not this task's code).
- **Easy Setup for each game.** The rule (`easy-setup-cases.json`): `start`, and a required input of role `game` or
  `disc` that is not a shared type. Each game lists one such input of its own (`rom-<id>`, a zip or a folder); "Easy
  Setup for a game asks only for its own and the shared ones", and an input no game lists would be shared, so none
  is. With Easy Setup skipped the launcher runs the program with no arguments at all: no game named, the game select.
- **The release's name.** The docs' example is `MyRecomp-v1.2.0-Windows-x64.zip`; the launcher picks the system and
  the processor from the words in the name, so launcher.md's `RoseGarden-<version>-windows-x64.zip` is kept. A
  `.sha256` file beside it is never taken for the game.
- **The `.sha256` ends with a line feed alone** (since 0.1.1, the `release-0-1-1` task). CMake's `file(WRITE)` opens
  its file in text mode, so on Windows its `\n` became CR LF, and `sha256sum -c` on Linux and macOS read the carriage
  return as part of the zip's name and reported it missing. make_release.cmake now writes the line with
  `file(CONFIGURE ... NEWLINE_STYLE UNIX)`; `release-zip-contents` reads the file back byte for byte against the zip's
  SHA-256 (taken by Windows' CNG, not CMake). The release workflow's `Get-Content -TotalCount 1` reads either ending.
- **The schema is GPL-3.0** (RecompLauncher's licence; the file has none of its own). The task asked for a copy in
  `packaging/`; this repository holds nothing under the GPL, so `packaging/schema.pin` pins its URL, commit and
  SHA-256 instead, the build fetches it into `build/release/package/` (as it fetches SDL) and the self-test's
  `manifest-valid` step checks the manifest against it (and the release workflow again with Python's `jsonschema`).
- **The Visual C++ runtime.** The release build imports `MSVCP140.dll`, `MSVCP140_ATOMIC_WAIT.dll`,
  `VCRUNTIME140.dll` and `VCRUNTIME140_1.dll` (its import table, read by the self-test), which a fresh Windows does
  not have. The zip carries Microsoft's redistributable C++ runtime beside the program (app-local, as Visual Studio's
  licence allows), beyond the task's list of files; `release-zip-contents` checks every import is Windows' own or in
  the zip. Linking the runtime statically would mean building the machine library (and the headless runner that
  shares it) differently.
- **The zip's top level** holds `RoseGarden.exe`, `recomplauncher.json`, `README.txt` (for players), `assets/`,
  `lang/`, `licences/` (each licence text: MIT asks for its notice with every copy, BSD-3-Clause for its notice in a
  binary's documentation) and the runtime DLLs. The docs also accept one folder on top; files at the top keep the
  manifest beside the program literally.
- **No game named, nothing known.** The owner's decision is that the program started with no game named opens the
  game select. With no set known for any game (a first start outside the launcher) it opens the screen that says how
  to supply one, which docs/spec/app.md requires; with any set known, the game select, the game played last ready
  behind it.
- **A read-only program folder, from an elevated self-test.** `release-zip-contents` makes the unpacked folder
  read-only with a deny entry for this user (write data, add file, add folder). A process run as administrator with
  the backup and restore privileges on (as foreman's worker runs) is let past that entry by `CreateDirectory`, which
  opens with backup intent: a file was refused but a new folder was not. The self-test turns those two privileges off
  while the folder is locked (the started program inherits that) and turns them on again after.
- **Not verified:** how the launcher fills `{input:...}` for a folder input (taken to be the folder's path), how the
  catalog shows the pack, and whether it reads `help` for an input that is not the copy box. `config` and `settings`
  (the launcher's own page for settings.toml) are not written yet.

## The game's frame counter (the `gadgets` task, 2026-12-20)

- **Ibara counts its finished frames in the long word at work RAM 0x0C286298** (32 bits, big-endian). It goes up by
  one in each board frame in which the game's main loop finishes a frame, and stands still in a board frame whose
  drawing repeats the one before because the game had not finished (slowdown). The speed gadget's percentage is the
  share of the last 60 board frames in which it changed (`app/src/gadgets.cpp`, `kMemory`).
- **How it was found.** The headless runner's `--ram FIRST LAST FILE` (a research aid added for this: work RAM at the
  end of each frame) over scenarios/long-play.toml with `--cpu-timing cache`, frames 3720-3800, where the drawing
  repeats every other frame (the trace's `fb` of frame n+1 equal to that of frame n). Every aligned 16- and 32-bit
  word was compared with the frames' "new drawing" flags; six long words go up by exactly one on the new drawings and
  stand still on the repeats there (0x0C21F880, 0x0C26D15C, 0x0C26E50C, 0x0C286298, 0x0C3914B0, 0x0C391504).
  0x0C286298 is the one that counts from the game's start: 3119 at frame 3720, 601 frames behind the board, the
  first picture being drawn at frame 600 (recompiler timing); the others count from the credit or the stage.
- **Verified.** Frames 2400-2490 of the same run (stage 1, eight repeated drawings 8 frames apart: 2406, 2414,
  2443, 2451, 2459, 2467, 2475, 2483): 0x0C286298 stands still in exactly those frames and goes up by one in the
  other 83. Frames 5040-5140 (the credit over, a still screen whose picture repeats now and then although the game
  runs): it goes up every frame, the repeats being pictures that did not change, not slowdown. So it is the game's
  frame count, not a count of pictures that differ. Between frames 3800 and 5040 it went up 1240 in 1240 frames
  (no slowdown there). The self-test repeats the check in play every run (`speed-gadget-tracks`).
- **The slowdown does not depend on the clock or on when the coin goes in.** The same run with the RTC at the
  self-test's 2026-12-18T06:12:00 repeats the same 42 drawings from frame 2380 to 3999 (2406 ... 2483, 2902,
  3729-3785 every other frame, 3788, 3791, 3794, 3797); with every input 70 frames later, the same 42 come 70 frames
  later. The program's board waits behind the menus at frame 1560, past long-play's coin at 1500, so
  `speed-gadget-tracks` presses long-play's inputs from a coin 10 frames into play and tracks 850 to 2330 frames
  after it, over both slowdowns.
- **Ibara Kuro Black Label counts its finished frames in the long word at work RAM 0x0C2B039C** (32 bits,
  big-endian), one board frame ahead of the picture: it stands still in the board frame before each one whose drawing
  repeats the one before. Found as Ibara's was, over scenarios/blk-long-play.toml with `--cpu-timing cache` (a
  throwaway script under local/, the runner's `--ram`): frames 8261-8330 repeat 7 drawings 8 frames apart (8275 ...
  8323); no word goes up exactly on the new drawings, and two long words go up by one in every frame but the 7 before
  them (8274 ... 8322): 0x0C2380B0 (379 at frame 8260, counting from the stage) and 0x0C2B039C (7652 there, 608
  behind the board: from the game's start). Verified on 0x0C2B039C: frames 13791-13890 (11 repeats, 13802 ... 13882
  every 8) it stands still in exactly the 11 frames before them (13801 ... 13881); frames 5701-5800 (one repeat at
  5747) still at 5746 alone; frames 6941-7040 (attract screens whose picture repeats 82 times without slowdown) it
  goes up every frame. From frame 5700 (5093) to 8260 (7652) and 13790 (13174) it fell behind the board by just the
  stills counted between. The speed gadget's window of 60 frames makes the one-frame lead of no account.
- **Pace by the clock.** The program paces the board at 60.024 Hz by `SDL_GetTicksNS`, nudged at most 0.5% to keep
  the sound queue at its target (App::frames_due). `pace-by-clock` measures ten seconds of play by the clock.
- **CPU timing in the program.** Settings > Game > CPU timing (on by default) powers each new board on with the cache
  timing model (`Machine::set_cpu_timing`); off is MAME's interpreter timing. A board that has begun a credit keeps
  its timing; one still booting or waiting behind the menus is powered on again with the new one. Replays write
  `cpu_timing = "cache"` or `"interpreter"` and play back with it; a replay without the line was made before the
  setting, under the interpreter timing. A state loaded switches the board to the timing its recording names (the
  machine state holds the cache model's state but not the switch), so a credit is under one timing from power-on.

## Rank, medals, items and bombs (the `gadgets-rank` task, 2026-12-20)

Ibara's, read in the program (MAME's unidasm over the byte-swapped `ibara_u4`, `-arch sh4be -basepc 0xC000000`: the
program runs from work RAM at 0x0C000000, so its tables are read there) and verified by behaviour with the headless
runner's `--ram FIRST LAST FILE` and two aids added for this task: `--ram-window BASE LENGTH` (only that piece of
work RAM in each frame) and `--ram-every N` (every Nth frame). The runs: scenarios/long-play.toml's presses 70 frames
late (as the program's credit has them), `--cpu-timing cache`, the RTC at the self-test's 2026-12-18T06:12:00, and
for the medal falling, nothing pressed from frame 3000 to 3199 but the stick left from 3000 to 3149 (scripts under
local/, thrown away). All big-endian. In `app/src/gadgets.cpp`, `kMemory`; the self-test checks each against the
game in every run (`gadget-rank-moves`, `gadget-medal-chain`, `gadget-item-order`, `gadget-bombs`, from
`app/src/gadgets_play_selftest.cpp`), and its frames are the ones below, to the frame.

- **Player 1's block at 0x0C283794** (player 2's 0x280 on). +0x000 a long whose top byte is the state: 0xDC in play,
  0xE0 hit, 0xA0 coming back, 0 after the game is over (before the credit the block holds what was there: the
  gadgets count only those three as play). +0x253 lives (byte), +0x254 shot level, +0x255 the count toward the next
  level, **+0x256 whole bombs (byte, 0-4), +0x257 bomb pieces (byte)**, +0x270 score (long). The piece pickup
  (0x0C06D4C0) adds one, and past 38 makes them a whole bomb (pieces back to 0; at 4 bombs they stay at 40); a whole
  bomb item (0x0C06D3C0) adds a bomb; coming back after a life adds 20 pieces.
- **The game's display of bombs** (0x0C05E500 the whole bombs, 0x0C05E560 the pieces: two rows of 20, cells from the
  table at 0x0C162AB0 written into the text layer at 0x0C21E108). In the upright picture (240 x 320): the pieces'
  first row is 20 places 4 pixels apart from x 32, each a 4 x 8 icon from y 308 (the even and odd places drawn in
  slightly different colours); a whole bomb's icon stands at x 1-6, y 303-315. Verified: in the self-test's credit
  the row counted from the board's picture equals the pieces (to 20) in all 1925 frames checked, over a use at frame
  1984 (with no whole bomb, a bomb takes 20 pieces: 20 to 0), pickups at 3128, 3212 and 3336 (1, 2, 3), and the 20
  given back with a life; the icon is there in every frame with a whole bomb (from 3032) and in none of the frames
  without. Not seen: more than 20 pieces (the second row) and more than one whole bomb; the gadget shows the bytes
  as the game holds them and the self-test does not claim the second row.
- **The rank: the long word at 0x0C27DFF8, lower is harder.** The routine at 0x0C05B740, run as a credit starts,
  sets it and its ceiling (the long word at 0x0C21F5E4) both to an entry of the table at 0x0C161AE0 (0xF80000 down
  to 0xC00000 by 0x80000), chosen by the byte at 0x0C21F5E0 (3 from frame 215 of the self-test's board: 0xE00000).
  In the first stage it then takes (word at 0x0C220C36) x 0x4000 from the rank through 0x0C060350 (0x0C05B7A0): that
  word is 0x40 here (set at 0x0C04EEF8 from the table at 0x0C160448, 0x40 or 0 by bit 0 of the byte at 0x0C21F7F9,
  whose meaning was not looked for), so the credit starts 0x100000 below its ceiling. Runner dump of the self-test's
  credit (long-play's presses 70 frames late, cache timing): rank 0 / ceiling 0x20050 until the coin, both written
  at frame 1577, ceiling 0xE00000 and rank 0xD00000, then 0xCFFFB0 at 1635 (-16 a frame from the start at 1630).
  0x0C060350(n) takes n from it while it is above n (the rank rises):
  16 every frame of play, 20 for each shot fired, and for items 0x1000 (power), 0x2000 (piece), 0x10000 (option,
  shot level), 0x20000 (bomb), 0x80000 (extend), 0x100-0x400 (bonus). 0x0C060D60(n) adds n up to the ceiling (the
  rank falls), called once, from 0x0C066312, when the counter at +0x269 of the player's block reaches 60 after a
  hit: n from the table at 0x0C16D400 by lives (0x400000, 0x200000, 0x100000, 0x80000 ...), and the same routine
  then takes the life (0x0C0663C0), so the rank falls in the very frame the lives go down. The program's own debug
  display (0x0C05DDA0) prints it after "R". Verified in the self-test's credit: it rose 18.02 a frame over 1199
  frames with the shot held and 16.50 over 759 without (items' steps left out), and fell at frames 2578 (lives 2 to
  1, by 0x100000: 0xCEE000 to 0xDEE000) and 3032 (1 to 0, to the ceiling 0xE00000). The gadget shows it as a gauge
  that fills from the difficulty's entry of that table (empty) to 0 (full), after Black Label's own ("Gadgets for Black
  Label and Pink Sweets"), with a mark where the ceiling is once the game has lowered it, and the raw word beside it.
  Another routine (0x0C0615D0) scales the rank, its ceiling and the long word at 0x0C395088 by 3/5; when it runs
  was not looked for (not before frame 3032 of the self-test's credit, where the second life lost brought the rank
  back to 0xE00000).
- **The medal chain: the byte at 0x0C392D78, the step (0-18).** A medal is made with the step in its +8 (0x0C06B7F0);
  taking it (0x0C06BAD8) sets the step to its own +1 (at most 18) and scores the step's value; when a medal leaves
  the air untaken and no other medal is in the air (0x0C06B480), the step goes back to 0. The value of each step:
  item kind 3's table, whose address is at 0x0C177790 + 8 x 3 (0x0C176E44): 16 bytes a step, the score at +4: 100 to
  900, 1000 to 9000, 10000. Verified: taken at frame 2757 (step 0 to 1, a medal of step 0, the score up by at least
  100), let fall at 3164 (the medal of step 1 made at 2998 left untaken, none other in the air: back to 0).
- **The items in the air: 0x140 of 0x54 bytes from 0x0C38C064.** +0 flags (0xD0000004 in the air, 0xC0000000 being
  taken, 0 free), +4 kind, +8 step or type. The pickup handlers from 0x0C06D0B0 by kind: 0 power (0x0C06B850, toward
  the next shot level), 1 option (0x0C06BB60, +8 its type), 2 bomb piece (0x0C06D4C0), 3 medal (0x0C06BA60), 4 shot
  level (0x0C06D1A0, a whole level, to 4), 5 bomb (0x0C06D3C0), 6 extend (0x0C06D290), 7 bonus (0x0C06D370, +8 0-3:
  100 to 800). A taken item's kind becomes 11 + the player.
- **The drop order: bytes at 0x0C177840**, `0 3 0 3 13` four times then `0 3 0 3 4`, 0xFF after. An item carrier
  that dies calls the spawn (0x0C06B730) with code 0, which takes the code at its place (the byte at 0x0C275DC8, or the
  one after it while the title's demonstration runs: + the byte at 0x0C21CA15), moves the place on, and at 0xFF
  starts again from the first. Codes (the switch at 0x0C06B76E): 0, 2, 4-7 the kind of that number; 1 an option of a
  type picked by chance; 3 a medal at the chain's step; 8-14 an option of type code - 8. Verified: the place moved on
  at frames 2379, 2653, 2689, 2998 and 3587, and each time the item that came into the air was the one the gadget
  showed the frame before (power, medal of step 0, power, medal of step 1, option of type 5). Not only carriers take
  from it, most items never do, and the place is indexed by a byte, not picked by a flag: "What takes from the drop
  order" below.
- **Left out.** The other two games' are in "Gadgets for Black Label and Pink Sweets". The option types' names are not
  known: the gadget says OPTION. Player 2's values are at the same offsets in their block but were not checked; the
  gadgets show player 1's.

## Bosses: health and time on screen (the `gadgets-boss` task, 2026-12-21)

Ibara's, read in the program (unidasm, as in "Rank, medals, items and bombs") and in dumps of the enemy slots from the
headless runner (`--ram-window 0C26CD40 8700`, `--cpu-timing cache`, the RTC at 2026-12-18T06:12:00): the
achievements' self-test's credit to frame 13,500 (every third frame), and a credit with the same kind of presses that
continues through all six stages to the ending, 130,000 frames (every twentieth). In `app/src/boss_watch.*`.

- **The enemy slots: 192 of 0xB4 bytes from 0x0C26CD40.** +0x00 flags (0 free), +0x04 the kind (which death handler, in
  the table at 0x0C1D97A8), +0x24 and +0x28 the place (16.16: up from the playfield's foot, 0 to 319 inside it, and
  across with 512 at the middle), **+0x3C the health, a word** (the word after it is something else: 0x8080 on stage
  1's boss), +0x40 the score, +0x7C the slot it hangs from, +0x82 a word that differs each time a slot is used again,
  +0x84 frames left of the flash a hit sets (from 6).
- **Flags.** 0x80000000 live; 0x02000000 and 0x01000000 a shot can hit it; 0x4000 fixed to another, which takes its
  damage (0x0C0A03F0), so its health is not its own; 0x8000 a big enemy's body, what the ship's options hold on to
  (0x0C06A39C); 0x100 in the fight: a part copies it from what it hangs from (0x0C0A0670), and with it is drawn before
  the ground and offered to the shots, without it neither. Stage 1's boss passes over the whole screen under the
  hangar's roof and out into the bay before the bit is set.
- **Damage** (0x0C0A0730: the player, the slot, the weapon, the damage) comes off the word at +0x3C; when none is left it
  is set to 0 and the kind's handler runs. The callers add the score at +0x40 (0x0C05E8xx, 0x0C05ECxx), though not
  always: of the long credit's nine cores whose health ran out, four brought no bonus (one while the player was being
  hit; why the others was not looked for). So the gadget goes by the health.
- **No time-out to show.** No counter common to the bosses was found: each boss's handler has its own clock and limits.
  Stage 2's and stage 3's bosses left with health to spare 9,060 and 9,040 frames after they came into the slots, with
  no bonus; stage 4's was still there after 12,000. So the gadget counts up, in the game's own frames (0x0C286298),
  60 to the second, and says ESCAPED of one that went with health left. After a game over with
  the boss still there the game empties all the slots at once (frame 9990 of the self-test's credit left alone from
  7425) and the stage counter (0x0C392B08) goes back below 2 only later (11730): with nobody in play and no enemy live
  the panel is blank, not ESCAPED.
- **What is a boss.** A big enemy (0x8000) with health of its own that scores 50,000 or more; the highest score, then
  health, is the core. Over the long credit that picked these and nothing else (frames to the nearest 20):

  | Stage | Kind | Core's score and health | In the fight from | To | |
  |---|---|---|---|---|---|
  | 1 | 0x05 | 100,000, 188 | 7091 | 11071 | beaten |
  | 2 | 0x2D | 100,000, 90 | 18671 | 27531 | escaped |
  | 3, mid | 0x30 | 50,000, 26 | 31111 | 31747 | beaten |
  | 3 | 0x33 | 100,000, 253 | 35891 | 44911 | escaped |
  | 4, mid | 0x29 | 50,000, 61 | 48551 | 49651 | beaten |
  | 4 | 0x2A | 100,000, 500 | 57771 | 69811 | beaten |
  | 5 | 0x41 | 100,000, 312 | 86031 | 91451 | beaten |
  | 6, mid | 0x45 | 50,000, 125 | 98291 | 101071 | beaten |
  | 6 | 0x4A | 100,000, 318 | 104711 | 114711 | beaten |
  | 6, last | 0x4A | 300,000, 377 | 115371 | 122711 | beaten |

  GUESS: the 50,000. Other big enemies score up to 40,000 (kinds 0x19 and 0x1B, health 19 at most; 0x2C 10,000), so the
  line stands between two values that were seen, not on one the program names; no mark of the game's own for "boss" was
  found.
- **It has come** in the first frame an enemy of the core's kind, with health of its own and the 0x100 bit, is inside the
  playfield. Stage 2's boss is in layers and its core only joins last (25951), so any of its kind counts.
- **Its parts** are the others of its kind with health of their own that a shot can hit now. GUESS: only those that score
  10,000 or more get a bar; stage 1's boss alone has some thirty small ones worth 1,000 to 5,000.
- **Verified on stage 1's boss** (`gadget-boss-bar`): in the self-test's credit it comes at frame 7041 with 187, in all
  its frames the health shown is the slot's word, every fall is in a frame that starts the hit flash, and it reaches 0 at
  11880, the frame the score goes up by 100,010. The clock moves with the counter in every frame, over the one frame of
  slowdown in the fight, and ends at 4838 (80.63 s).
- **Save states** carry a `gadgets` line in their head: the counter at the stage's start and at the boss's, and what each
  part's health was at its most. A state without the line loads as before; a boss already there has no time then.

## Score pace (the `gadgets-boss` task, 2026-12-21)

- **The same point of the game** is the stage (the byte at 0x0C392B08, "Achievements and leaderboards") and the game's
  frames (0x0C286298) since that byte changed. The frames of the ship select and of slowdown so count for nothing. The
  long word at 0x0C21F880 counts the credit's frames from Start and goes on over a stage's end; the word at 0x0C283CA4
  starts again with each stage but is the stage script's own time.
- **The best credit's curve** is `{data}/<game id>/saves/best-pace.txt`: each stage's length, then a line for each change
  of the score. A credit past the best's end is held against its last score.
- **A credit's run ends** at its first game over, at the ending, or as the player leaves it for the title menu or
  closes the program; continues add nothing, and a credit player 2 joined, or with a state loaded, slow motion or frame
  advance in it, is shown and never kept.
- **Verified** (`gadget-score-pace`): three credits, each frame's difference against the first's scores as the self-test
  noted them from the game's memory.

## Gadgets for Black Label and Pink Sweets (the `games-gadgets` task, 2026-12-21)

Each address was found in that game's own program (its code after boot, dumped from the headless runner and read with
unidasm; Ibara's routines were matched against it by shape, then read again there), then checked by what the game does:
in recordings of work RAM over credits of 3,000 to 12,500 frames (scripts under local/, thrown away), and in the program
by the self-test, frame by frame (`blk-gadgets`, `pink-gadgets`, app/src/games_gadgets_selftest.cpp). The table is
`kMemory` in `app/src/gadgets.cpp`. Values that take an hour's play to reach were set with a new research aid, the
runner's `--poke FRAME ADDR:HEX` (`Machine::poke_work_ram`), and the game's own code watched from there.

| | Ibara | Black Label | Pink Sweets |
|---|---|---|---|
| Speed, inputs, next drop, boss, score pace | yes | yes | yes |
| Rank | yes | no: the game draws its own | yes: the game shows none |
| Shot power | no | yes, in its place: the game does not show it | no |
| Medal chain, bombs | yes | yes | no |
| Ships in stock | no | no: its icons are right | yes |
| Shield and ship's speed | no | no | yes, in the bombs' place |

### Black Label's own rank gauge

Drawn by 0x0C0703C0, called from 0x0C06CA14.

- **The value**: the long word at 0x0C297A3C, LOWER is harder: 0xFFFFFF the easiest, 0 the hardest. Its ceiling
  (0x0C237C0C) is 0xFFFFFF too; both are set by 0x0C06D6E0, and each ship that comes back puts the rank back to the
  ceiling (0x0C06D2FA), so a life lost empties the gauge. 0x0C071C90(n) makes it harder, 0x0C071CC0(n) easier (only the
  bonus item, 0x0C07E440, calls it).
- **The range**: width = ((0xFFFFFF - rank) >> 8) x 0x46 >> 16, 0 to 70 pixels, 8 high; 70 only at exactly 0. So it is
  empty at the easiest and fills to the right as the game gets harder.
- **Steps and colours**: no steps. The whole bar has one colour that turns with the value: with d = 0xFFFFFF - rank and
  v = 2 x (d >> 16), red = max(0, v - 255), green = v up to 255 and then 510 - v, blue = max(0, 255 - v): blue, green at
  the middle, red at the hardest. At 0 it flashes, by bit 1 of the frame counter. It fades while a ship is near.
- **Ibara's gadget after it** (and Pink Sweets'): empty at the easiest a credit begins with (the difficulty's entry in the
  table at 0x0C161AE0), full at 0, one colour that turns with the value (the poster's teal, gold, crimson), flashing at
  the hardest. Ibara's rank moves far less: 900 frames of held shot are 0.7 of the gauge's 348 pixels, a life lost 25, so
  the last pixel is drawn in part and the creep can be seen. `rank-gauge-direction` measures the gauge on the picture:
  25.00 px before the shot was held, 25.70 after 913 frames of it, 1.00 once a life was lost.

### Black Label

- **Player 1's block** 0x0C29D1D8, 0x2A0 bytes: +0 state (0xDC on, 0xE0 hit, 0xA0 coming back, 0 out), +0x25A lives, +0x25B
  shot level (0 to 6), +0x25C power items toward the next, +0x25D whole bombs (to 4), +0x25E pieces (40 make a bomb),
  +0x290 score.
- **Shot power**: the items each level needs are the bytes at 0x0C189BEC (1 2 3 4 5 6). Verified: 12 changes, each in the
  frame a power item left the air, by one item or one level as the table says; 8 lives lost each took a level and the
  count.
- **Medal**: the step, a byte at 0x0C3C53E0 (0 to 18), Ibara's rule; the scores by kind from 0x0C189B20. Verified: 4 taken,
  2 chains ended as the last in the air was let fall.
- **Items**: 0x140 slots of 0x60 bytes from 0x0C3BC7CC, flags, kinds and steps as Ibara's. The drop order, bytes at
  0x0C189BD0 (Ibara's), its place 0x0C28F608 (+ the demonstration's byte 0x0C22E015), spawn 0x0C07CC00. Verified: 23 drops
  of 23 as shown the frame before.
- **Bombs**: verified against the game's display in 5,107 frames, none wrong. The row of pieces starts 8 pixels further on
  for each whole bomb before it, and is drawn faded while the ship is near (those frames left out).
- **Boss**: slots from 0x0C286578, 0xB4 bytes, laid out as Ibara's; damage routine 0x0C0A8E90. Stage counter 0x0C3C4170 (0,
  1, 2 as Ibara's), frame counter 0x0C2B039C. Verified on stage 1's: in the fight at 7154, health 168, the slot's word in
  all 3,727 frames, 0 at 10881. Its slot says 100,000 but the score rose by 3,020 in that frame, then in bursts: the
  game does not pay the number as it stands (how it pays was not looked for). The gadget goes by the health. The game
  draws a bar of its own for the boss; the gadget adds the share left, the parts and the time.

### Pink Sweets

- **What runs**: the byte at 0x0C4535F7 is 0 on the title, the ship select, the demonstration and the score tables and 1
  in a stage. The state byte alone will not do: it is 0xCE (on) in the ship select and the demonstration too. The byte
  before it, 0x0C4535F6, is the mode the credit plays (it picks the score table; 0 in these credits). The stage: the byte
  at 0x0C5C00CA (0 the first, 0xFF for a frame as a credit is set up).
- **Player 1's block** 0x0C49C5DC, 0x2B8 bytes: +0 state (0xCE on, 0xE0, 0xA0, 0), +0x18 and +0x1C the place up and across,
  +0x27B ships in stock, +0x286 the shield's charge, +0x288 the speed's place, +0x298 score. Frame counter 0x0C4AE8B4: it
  stands still in the frame of a repeated picture or in the one before.
- **Ships in stock: past five the game's display is wrong, and at six the stock never goes down.**
  - Drawn by 0x0C078300 from the table at 0x0C107C4C, which has pictures for 1 to 5; 6 and 7 read on into two icons.
  - A 1UP (0x0C084700) adds one while there are five or fewer, so six is the most; at six it gives score instead.
  - A ship lost is taken as it is back in play, 240 frames after the hit and 60 after it starts coming back (0xA0), by a
    jump table at 0x0C07EB68 (offsets 1E, 3E x 5, 58): 0 is the game
    over, 1 to 5 lose one, and **6 jumps past the subtraction**: the ship comes back and six stay. Past 6 the ship
    never comes back (seen with 9 set). Mode 3 takes none at all (read in the code, not played).
  - Verified in one credit, five ships and the hits for a 1UP set in memory: 5 to 4 by a loss, 4 to 5 and 5 to 6 by real
    1UPs, 6 to 6 by two losses, then 2, 1, 0 by losses; with six held the game drew two icons in all 796 frames, and
    otherwise never more icons than the gadget's number. The gadget says ENDLESS at six.
- **1UPs come from hits**: when the word at 0x0C4A3AB6 (hits, counted at 0x0C075E4A) less the one at 0x0C3AE102 (another
  weapon's) is over 2,500, a carrier shot down higher than 0xA0 (the upper half) drops one and both go to 0; one shot down
  lower gives the drop order's item (0x0C082AB0). Verified: 5 drops of 5 on the right side of that line.
- **Items**: 0x160 slots of 0x6C bytes from 0x0C5B68EC; in the air with the flags 0xC0800000 and a kind of 0 power, 1
  option, 2 medal, 3 1UP, 4 bonus (handlers from 0x0C1087F4). The order is 8 pairs, kind and type, at 0x0C108E36: power,
  medal, power, medal, power, medal, option, medal; its place 0x0C4240A4 (+ the demonstration's byte 0x0C3AE11C).
  Verified: 10 drops of 10, one more taken by the ship in the very frame it came. The 1UP rule is the spawn's, for any
  item made in the upper half, not the carrier's: "What takes from the drop order" below.
- **No medal gadget.** A step byte (0x0C5C0162) exists, but Pink Sweets has no medal chain as Ibara has it.
- **Shield**: the charge grows by one a frame from 20 frames after the shot (from the start of a short press) to 0x80, and
  goes to 0 when the shot is pressed; a full one is let go as the rose (0x0C0984B0). Verified: 655 changes, and the bar on
  the game's own display (0x0C078540) as long as half the charge in 286 frames.
- **Speed**: shot and button 2 pressed together (0x0C07A850) move a place round 0 1 2 3 4 5, which the table at 0x0C108330
  turns into speeds 0 1 2 3 2 1. A speed is a share of the chosen ship's own: 0xC0, 0x100, 0x180, 0x200 of 256
  (0x0C108336). Verified by the ship's place: 2.06, 2.75, 4.12 and 5.50 pixels a frame.
- **Rank**: the long word at 0x0C453AB0, lower is harder; ceiling 0x0C3B0B08; the difficulty's (byte 0x0C3B0AF8) from the table
  at 0x0C106C10, 12 bytes apart. 0x0C0781A0 makes it harder, 0x0C078EA0 easier as a ship is lost. Verified: it rose in play
  and fell at each of 10 losses.
- **Boss**: 192 slots of 0xCC bytes from 0x0C416968: +0x2C and +0x30 the place, +0x44 health, +0x48 score, +0x96 the generation;
  0x20000000 cannot be hit; damage routine 0x0C084F10. Its mid-boss's core has not the big flag 0x8000, so the gadget does
  not ask for it. Verified on stage 1's: in the fight at 10224 with 169, the slot's word in all 913 frames, 0 at 11137,
  where the score rose by 100,080 (in two other credits by 10,000 and 10,020 for the same boss; why was not looked for).
  Its health was set to 2 after 900 frames; the falls before that are the game's own.

A core scores 50,000 or more in these two games as in Ibara: a guess from their first stages, since seen in every stage
("Achievements for Black Label and Pink Sweets").

Not looked at: player 2's values in either game (the gadgets show player 1's).

## Achievements and leaderboards (the `achievements` task, 2026-12-20)

**The library.** Recomp Achievements built from source in the program's build (`app/CMakeLists.txt`, FetchContent of
`codeload.github.com/elripalda/RecompAchievements/tar.gz/3b95f14d195a56e24cc12608d52b408398bd561a`, SHA-256
e0dc19f2...181f4c, `SOURCE_SUBDIR sdk`; static `rl_achievements`, C99, with rcheevos and cJSON inside, both MIT). The
release carries its three licences (`packaging/make_release.cmake`). Read in its own docs (docs/SPEC.md,
docs/adding-it.md, sdk/include/rl_achievements.h, examples/), which differ from `docs/spec/launcher.md` here:

- **Test Mode.** Outside the launcher the library is not only silent: with `RL_ACH_TEST` set (to a list file, or `1`
  for no list) it runs a Test Mode that checks the list, writes every unlock (`Unlocked #id "Title" from event
  "name"`), every score (`Leaderboard #id: value`) and every unknown event (`PROBLEM: event "x" isn't on your
  list...`) to `RL_ACH_TEST_LOG` (default `rl_achievements_test.log` in the working folder), which each
  `rl_ach_init` truncates. Its first lines are `Test Mode: no launcher...` and `List: N achievements, memory rules
  running: 0, leaderboards: 0`: its "leaderboards" there are only those it runs from memory rules (`load_list` in
  rl_achievements.c), none in an events list, whose boards the program sends. Test Mode does not check a board's id
  against the list (`rl_ach_lboard` sends whatever it is given), so the self-test does. It runs on Test Mode
  (`app/src/ach_selftest.cpp`), fast-forwarded, which is not casual; with neither `RL_SESSION` (`app/src/ach_selftest.cpp`); with neither `RL_SESSION`
  nor `RL_ACH_TEST` every call is a no-op, as launcher.md says.
- **Leaderboards are in the list** (adding-it.md, "Leaderboards step by step"), beside the achievements, with `id`,
  `title`, `description`, `format` and `lower_is_better`; not in `recomplauncher.json`. The list for Ibara is kept in
  `packaging/achievements/ibara.json` in the hosted format (format 1) to be sent to the hub; the program also reads
  it (copied beside it into `assets/achievements/`) to show the Records page and to fire only the events the list
  has. The hosted copy is the one that counts.
- **`console`** is left out of the list: the format's values are home consoles, and an `events` list needs none.
- **`rl_ach_save_loaded()` / `rl_ach_casual()`.** adding-it.md asks for them on a save load and on cheats. The task
  forbids them (launcher.md: they make the whole session casual for good). The program instead fires nothing and
  sends nothing in a casual credit, a replay or the attract demo, so the library never sees anything a save state
  made (`ach-casual-silent`, `ach-replay-silent`).
- **The game id** given to `rl_ach_set_info` is the list's `game`, `rose-garden--ibara` (the pack's
  `<recomp id>--<game id>` form). Still to be confirmed with the maintainer, as launcher.md says; a hello whose id
  does not match the launcher's is only noted in the library's dev log.

**What the tracker reads (Ibara).** `app/src/ach_tracker.cpp`, `kMemory`, beside the gadgets' player block and
medal step (findings above). Found with the headless runner and a new read-only aid, `--watch FILE
ADDR:LENGTH[,...]` (a line `FRAME HEX...` whenever a watched byte changes), on 170,000 frames of random play with
continues and a credit without, `--cpu-timing cache`:

- **The stage counter, the byte at 0x0C392B08**: 0 before a credit and in the attract demo, 1 at the ship select,
  then 2 to 7 for the six stages (from frame 42 of a power-on until the program first sets it, at the first Start in
  the long run, frame 1560, it holds 0xEC: only 2 to 7 are a credit). The stages, by the name id at 0x0C22486E and
  the HUD: PORTTOWN (01), CANYON (03), VALLEY (04), SKY HIGH (02), CASTLE (05), GARDEN (06). It moves on at the
  frame the next stage starts (frames 13555, 28344, 45760, 73471 and 93871 in the long run), the stage's clear.
  The routine that moves it on is 0x0C061550, command 2 of the stage script's table at 0x0C163354 (interpreter
  0x0C060E50).
- **A boss beaten: the score rises by 100,000 or more in one frame** (the boss bonus: 100,000 for stages 1-5,
  300,000 for the last; every other rise seen in one frame was under 53,000, the medal at most 10,000). Seen at
  frames 12967 (stage 1), 45293 (3), 72933 (4), 93382 (5) and 123287 (6); the stage moved on 467 to 588 frames
  after each. A boss can leave untaken: stage 2's left in the long run, no bonus, and the stage still moved on
  (28344), so the boss achievements are their own events.
- **The game cleared**: after the last boss's 300,000 the roses and the ending ran (the HUD still at GARDEN, the
  player still 0xDC, no game over), then the name id went to 0x0D at 124834, 0x0B, 0x0A, and the counter to 0 at
  125177 (the title), the score 0 from that very frame (352599 the frame before). So the game is cleared at the
  last boss's bonus, and a cleared credit's score is the one from the frame before the counter goes to 0.
- **The score's last digit counts the continues (to 9), and a continue resets the score** to that count (a fresh
  credit's score ends in 0; in the long run 1, 2, ... 9, then 9 again). The score never went down in a credit
  otherwise, so the tracker counts a continue by either sign: the state back in play from 0, or the score going down.
  A plain one-credit run is one where the counter went from below 2 to 2 while watched and no continue came; the
  scores sent are only those. The self-test checks the count against the score's last digit at stage 1's end
  (`ach-stage-clear-fires`).
- **Game over and continue**: the player's state (+0 of the block) goes from play (0xDC/0xE0/0xA0) to 0 when hit
  with no lives in stock; back to play is a continue, the lives back to 2 in the same frame. Without one (a second
  run): state 0 at frame 4230, the name id to 0x0B at 4891 and 0x0A at 5431, the attract demo (counter 0) at 5732.
  But a continue can also come straight from 0xA0, the state never 0: once in the long run (frame 109697, the last
  life coming back: lives 0 to 2, score 62039 to 9, 0xA0 to 0xDC), and the self-test's credit had one at frame 6717
  (the frame of its Start press) that the state alone missed. The score going down catches both kinds. Start in
  play with a credit in did nothing (a run with the self-test's presses, scripts under local/).
- **Lives**: the lives byte (+0x253) goes down in the frame the player comes back (0xA0 to 0xDC), and up only at a
  continue (0 to 2, the score going down with it) in all 170,000 frames of the long run: 84 rises, 83 from state 0
  and the one from 0xA0 above. No extend was seen, so the program has no extend achievement.
- **Bombs**: a bomb used shows as whole bombs (+0x256) going down, or the pieces (+0x257) going down with no bomb
  built (a bomb with no whole bomb takes the pieces: 20 to 0, 22 to 0). A bomb built is the bombs up and the pieces
  down in the same frame. Coming back after a life adds 20 pieces, and their overflow builds one in the frame the
  lives go down (80 times in the long run, each 0xA0 to 0xDC with a life less); built from pieces picked up, it is
  in play both frames with the lives unchanged (once in the long run, frame 158706: pieces 38 to 0, bombs 2 to 3).
  Only the second is the "Bomb Built" achievement.
- **Player 2's block, 0x280 after player 1's (0x0C283A14)**, verified by a credit started with Start 2 and played
  with player 2's controls (the self-test's presses): its state, lives and score moved as player 1's do in theirs
  (play at 1630, hit at 2531, back at 2682 with a life less, game over at 4304, continued at 4377 with the score 1),
  while player 1's state stayed 0 from the start to the end. In a credit started with Start 1, player 2's state went
  to 0 as it started and stayed there. The tracker follows player 1 only, so it counts a credit only while player 1
  has been seen in play and player 2 has not (`ach-player2-silent`: a player 2 credit to stage 1's end fires and
  sends nothing). A second player joining mid-credit was not tried; the rule stops the counting from the frame
  player 2 is seen in play.
- **Correction to the gadgets' findings: the byte at 0x0C21CA15 is not the stage.** It stays 0 through every stage of
  a credit and is 1 in the attract demo; the code at 0x0C06B868 uses it ×8 into 0x0C21CC8C, likely the ship chosen.
  (The drop-order place it indexes is then per ship, not per stage; the gadget does not depend on it.) Not used as a
  demo flag: the counter (0 in the demo) is. The drop order's spawn indexes its place and its kill count by this byte's
  value; the gadget now reads them so ("What takes from the drop order").

**Events, lists and scores.** 27 achievements (450 points), each an event the tracker fires at its frame, at most
once a credit (`ach_tracker_events`): each stage's clear and boss, the game cleared, one-credit stage 1, stage 3 and
clear, a stage without a miss / a bomb / either, a stage cleared on the last life, the game without a miss / a bomb
(bonus), the medal at 1,000 and at its top (step 18, 10,000) and a stage cleared with the top medal, a bomb built
from pieces, a full stock (4), and the score marks. Leaderboards: 1 the score of a plain credit, sent once as it ends
(game over or cleared); 2-6 the score as stages 1-5 end, sent at the clear, in a plain credit only. The self-test
checks the list against the tracker (`ach-list-valid`) and the events and scores by behaviour
(`ach-stage-clear-fires`, `ach-score-sent`). What was earned and the best scores are also kept in the data folder
(`records.json` beside the game's EEPROM), so the Records page shows them outside the launcher.

- GUESS: the score marks (1,000,000 and 5,000,000) are picked without a known one-credit score; the long run's
  random play made about 100,000 a stage with continues.
- Not looked at: the 2-ALL loop (none was seen after the ending), player 2's own achievements (the tracker reads
  player 1's block and counts nothing in a credit player 2 plays). Black Label and Pink Sweets are in the next section.

## Achievements for Black Label and Pink Sweets (the `games-achievements` task, 2026-12-21)

The tracker (`app/src/ach_tracker.cpp`) reads player 1's block, stage, bombs, medal, shield, speed, items and enemies
where the gadgets do (above); `kMemory` there holds what only the achievements need, a row a game. Found as the gadgets'
were, and read in each game's code. What comes late in a credit was reached with a new research aid of the runner's,
`--state-out FRAME FILE` and `--state-in FILE` (`Machine::save_state`, `load_state`): random play in pieces of 1,000 frames,
the ships topped up and the bosses worn down between them (`--poke`), 85,000 frames of Black Label and 116,000 of Pink
Sweets, each through its ending. Then each game was played whole the same way through the program's own tracker, by a
hook thrown away since.

| | Black Label | Pink Sweets |
|---|---|---|
| Stage ends (frames in the long run) | 9178, 21702, 31264, 43930, 57680 | 8772, 20652, 33732, 47892, 58694, 94227 |
| Last boss's end | 72169 | 108592 |
| Out of the credit | 75745 | 109755 |

- **The stages.** Black Label's counter is Ibara's: 2 to 7, and 8 as the ending's picture begins (Ibara's goes to 0), the
  score still there. Pink Sweets has seven stages, its byte 0 to 6. That byte reads 0 already while the ship takes off
  (258 frames, the scene's byte 1, the shield able to charge), then 0xFF for a frame as the stage is set up, then 0: the
  credit is counted from there. After its last boss the scene's byte goes to 0 and the stage's stays 6.
- **A boss is a core worth 100,000 in its slot**, health of its own, in every stage of both games; a mid-boss's is worth
  50,000. Some parts of bosses are worth 100,000 too, but their health is linked (0x4000). This answers the gadgets' guess about the later stages. A beaten boss's bonus does not land in one
  frame as Ibara's does (3,020 in the frame of Black Label's first), so a boss is beaten when its last core's health runs
  out. Slots worth 100,000 whose health was never above 0 are not bosses.
- **Bosses of two forms.** The second core's health is linked to the first (flag 0x4000) until the first one's runs out,
  then its own. In Pink Sweets' last boss (slots 0 and 28) that is the same frame (107112). In Black Label's fifth (slots 52
  and 78) it is two frames later (56061 and 56063); its waiting core is linked and big (0x8000) at once, as no other
  100,000 core of either game is, so the tracker takes the boss as still there. Black Label's last boss leaves a longer gap:
  its first core (100,000) runs out near 71500, a second worth **300,000** comes at 71643 and runs out at 72169. Only a
  300,000 one ends that game.
- **The rank gauge pays through the roses (Black Label).** The roses bombs leave are items of kind 7.
  - Its worth (+0x54) as it comes is (0x1000000 - rank) >> 16, at least 1, and 300 when the gauge is full (0x0C07CE20): the
    "x N" the game shows. 32 of 32 came with exactly the gauge's.
  - It takes others in as they touch and grows, +8 from 0 to 3, its worth doubling each time (up to 2,400; seen frame by frame
    from a full gauge).
  - Collected (0x0C07E440), it adds (worth + chain) x 10 to the score, the chain at +0x58, and makes the rank easier. Others
    fade. The tracker calls one collected when it goes out within 64 pixels of the ship as the score rises by that much: of
    17 that went out there, 16 were paid and 1 was not.
- **The graze chain (Black Label)**: a long word at +0x280 of the block, one more for each bullet grazed (0x0C06F0F2), at most
  39,999. The game shows "+N", a quarter of it. Every fourth sets the timer at +0x284 to 0x80; the chain is lost when that
  runs out or a bomb is used.
- **Modes.** Black Label's 0x0C297490 picks the score table; it is 0 unless the program is told to start past the first stage
  (0x0C239464), and only 0 counts. Pink Sweets' 0x0C4535F6: up held on the title gives 1 (HARDER), down 2 (EXTENDED), buttons
  1 and 2 held 3 (S.ATTACK, whose ships are never taken). In 1 and 2 the first stage ends just as in 0 (played to there),
  so they earn achievements but send no scores; 3 earns nothing.
- **Player 2's blocks** follow player 1's in both games (+0x2A0 and +0x2B8), checked by a credit started with Start 2: state,
  lives and score moved there while player 1's state stayed 0. A credit player 2 plays counts for nothing, as in Ibara.
- **Six ships in stock are endless in Pink Sweets** (above), and the fault earns nothing. No achievement asks for a stock;
  one asks for a 1UP picked up. "Without losing a ship" goes by the hit, not the stock. A ship lost and not taken shows in
  the frame it is back in play (0xA0 to 0xCE), the stock 6 before and after where 5 goes to 4 (watched with each). From
  there the credit counts as a continued one: the score it has then, made without the fault's help, is sent as its own,
  and no one-credit achievement, stage score or score mark comes after (a continue starts the score again, this does not).
  Clears still count, as they do with continues. Reaching six is not held against a credit, only a loss there.
- **Score marks.** Black Label's are the last and first places of its own table as it comes (0x0C06C140: 10,000,000 down to
  1,000,000). GUESS: Pink Sweets' (1,000,000 and 3,000,000) are what a good run on one credit reaches; its table starts at
  10,000 and tells nothing, and random play with endless ships passed a million in the fourth stage.
- **The whole games through the tracker**: on one credit each, ships topped up, Black Label's to frame 80,000 and
  Pink Sweets' to 118,000. Every stage's clear fired once, then the game's and the one-credit clear in the frame the last
  boss's health ran out (71243 and 103212), and the credit's score was sent once as it was left (6,140,290 at 74824 and
  2,382,300 at 104355). Nothing fired after that, the attract demo with them. Black Label's fifth boss counted twice there,
  its two cores two frames apart; with the rule above it counts once (played again from a state).
- The runner notes reads that are not modelled from Pink Sweets in some later stages (0x0334AB32, 0x125B274F and others).
  Not looked into.

**The lists.** `packaging/achievements/ibarablk.json` (26, 500 points) and `pinkswts.json` (25, 345 points), games
`rose-garden--ibarablk` and `rose-garden--pinkswts`, with Ibara's leaderboards (Pink Sweets one more, for its sixth
stage). `blk-achievements` and `pink-achievements` (`app/src/games_ach_selftest.cpp`) play a plain and a scripted credit
in Test Mode (Pink Sweets' also one that loses ships at six) and compare every event and score, by frame, with their own
reading of the memory; the clear again from a
state and the plain credit as a replay give nothing.

- Not looked at: a second loop, and a second player joining in the middle of a credit.

## The sound's level (the `sound-level` task, 2026-12-20)

The board's chip plays far under full scale (the cabinet's amplifier made it up), and the three games differ. Measured
on the headless runner's recordings of the scenarios (`--wav`, equal to MAME's sample for sample where a case compares
the sound: the coin-start and long-play scenarios of all three games), scripts under `local/`. RMS and peaks are 16-bit
sample values; LUFS is ITU-R BS.1770 integrated loudness of the mono signal, resampled to 48 kHz.

| long-play | whole RMS | whole peak | in play RMS | in play LUFS | in play peak |
|---|---|---|---|---|---|
| Ibara | 1166 | 9,549 | 1575 (-26.36 dBFS) | -26.32 | 9,549 |
| Black Label | 1359 | 23,082 | 1559 (-26.45 dBFS) | -26.75 | 10,434 |
| Pink Sweets | 603 | 5,514 | 957 (-30.69 dBFS) | -31.08 | 5,514 |

- **"In play" is frames 2200 to 3800**, where pictures every 200 frames show all three credits in their first stage.
  The whole recording is not used: each game's holds a different amount of silence, score tables and demo.
- **Black Label's loudest sounds are not in play.** Its peaks above 10,434 are the coin's sound (frame 1509, 22,003) and
  one sound a second under CONTINUE? (frames 4664 to 5260, 11,720 to 23,082), checked against the pictures. The
  task's note that its peaks stay under 10,000 does not hold for those. With them kept under full scale by the gain
  alone, Black Label could be raised by 2.8 dB only, so the gain follows the loudest play and those sounds are limited.
- **The gains** (`GameDesc::sound_gain`, app/src/games.cpp): Ibara 3.0 (+9.5 dB), Black Label 3.04 (+9.7 dB), Pink
  Sweets 5.0 (+14.0 dB). In play that gives -16.82, -16.79 and -16.71 dBFS RMS (-16.8, -17.1 and -17.1 LUFS). Black
  Label sets the level: its loudest play (10,434 at 48 kHz) times 3.04 is 0.968 of full scale at master volume 100%,
  just under the limiter's ceiling. The scenario's stretch decides: over coin-start's play (fire held, frames
  2200 to 3500) Black Label is 1.8 dB quieter than here and Ibara 0.6 dB, so passages of the games differ by more
  than the gains' error.
- **The volume settings** follow the square law as before (80% is a gain of 0.64, -3.9 dB), so at the default a game plays
  3.9 dB under the numbers above: 5.7, 5.8 and 10.1 dB over the board's bare samples. The game volume (50% to 150%,
  each game its own, `volume` under `[game.<id>]` in settings.toml) follows the same law: 70% is -6.2 dB.
- **The limiter** (app/src/limiter.cpp) is the last stage, on the finished mix at the device's rate (SDL's postmix
  callback), so what the resampler adds between samples and a menu sound over a loud passage are held too. It looks
  2 ms ahead (the sound is that much later), lets nothing over 0.97 of full scale and lets go with a time constant of
  100 ms. At 100% it is idle in play in all three games.
- **SDL's mixer clips.** SDL 3.4.22 adds a device's streams up with `SDL_MixAudio`, which cuts floats off at +-1.0
  (SDL_mixer.c) before the postmix callback runs. With the amplifier's gain on the stream alone, Black Label's coin
  sound reached the limiter already cut flat (103 samples in a row at the top, the limiter only 0.3 dB down). So the
  streams go into the mix 24 dB down and the last stage makes it up before it limits (`kMixRoom`, app/src/audio.cpp).
- **The menus' sounds** are three times as loud as before (+9.5 dB, as Ibara): over their loudest tenth of a second
  they are 6 dB (confirm) to 16 dB (a slider's tick) under the games' level in play.
- **Checked at the device.** `loudness-equal`, `menu-sound-level` and `game-volume-trim` play the credit in the
  program and measure what SDL is given after the limiter, not the numbers above. Measured there (2026-12-20): at the
  default volume -20.72, -20.69 and -20.61 dBFS RMS (Ibara, Black Label, Pink Sweets), 9.5, 9.7 and 14.0 dB over the
  same path without the amplifier at the same volume; at 100% the highest sample in play 0.877, 0.969 and 0.834, and
  from the coin on the limiter turned Black Label down by 6.5 dB at most (its coin's sound), the others not at all.

## The game select's cards, and Play on the release (the `select-polish` task, 2026-12-20)

- **One frame for the three.** The framed cards the games keep themselves are 205 x 224 (Ibara), 205 x 223 (Black
  Label) and none for Pink Sweets, which stood in with a 128 x 128 portrait; and Black Label's is Ibara's in another
  tint. Each card's picture is now laid from pieces already cut for the menus (`CardLayer`, app/src/games.cpp), in one
  frame of 230 x 224, shown at exactly 2x at 1080 rows: Ibara, its title's rose and logo; Black Label, its title's sky
  with the white-haired figure over the sisters, and its logo 鋳薔薇黒 ブラックレーベル; Pink Sweets, its title's roses,
  the twin and the logo. No piece was added or moved, so the art caches of earlier versions still serve. The framed
  cards stay in the guide and on Settings' Game page.
- **How far apart.** Over a 20 x 20 grid of blocks, the mean difference of colour (0 to 255 a channel) between Ibara's
  picture and Black Label's is 58.3 on the screen at both sizes; between the two framed cards it was 15.7. `cards-even`
  asks for at least 45.
- **Scales that are not whole.** At 1280 x 720 the frame is 307 x 299, 1.33 times its size. It is drawn with SDL's
  `SDL_SCALEMODE_PIXELART`, which keeps the pixels sharp and even; at whole scales with the nearest pixel, as before.
- **Titles.** All three at one size, on one line or two, the second line's room kept on every card; the selected card
  no longer rises out of the row. It has its game's colour round it and the menus' band behind its title.
- **Play on the release itself** runs `start.args` alone (the owner's test of the 0.1.0 zip), so the three `--rom`
  arguments are there, and each game's `args` are `--play=<id>`. On a game's tile the other games' inputs are left out,
  so nothing changes for it. The launcher gives the sets again at every start: one already remembered at the same path
  is not read again until its game starts, a new one is read and checked before the cards are shown.
- **A set given that is not right** is not remembered, and its game's card says so for as long as it holds: "This ROM
  set won't work" with the file's name across the head of its picture, and "ROM set error" where the game has no other
  set (one with a set that works stays ready). Its Game data panel opens on the check's result, file by file. A good set
  for that game, or Forget, ends it. When no game has a set that works, the first refused one has the full screen.
- **The Game data panel** covers the row of cards whole (1660 wide at 1080 rows, the row 1650 with the selected card's
  border) and is solid.
- **The guide waits for a game.** It is about one game (its set, its screen), so a first start with no game named opens
  the game select, and the guide comes when a card is chosen, before that game's title menu.
- **Games on the title menu** is never the entry a start opens on, nor is Quit: the menu then starts on Play.

## The screens before a ROM set, and Start held (the `before-rom` task, 2026-12-21)

- **The face is this project's own.** The check screens' letters (app/src/board_type.cpp) were drawn by hand for the
  program: 7 x 7 dots in a cell of 8 x 8, capitals only. No glyph comes from a ROM or from another font, so
  THIRD_PARTY.md has nothing to list for it.
- **The grid.** One scale for everything on a screen, the largest whole number of pixels a dot that leaves 53 columns
  and 33 rows: 4 at 1920 x 1080 (60 x 33 cells), 8 at 3840 x 2160. Where that is under 4, 30 rows do: 3 at 1280 x 720
  (53 x 30). A screen with more to say than fits takes a smaller scale. Lines stand on every second row where there is
  room (a set with one bad file has it from 1080p up), a note always right under the line it is about.
- **A game's mark** in the check's table is that of the set it has: a stray file or a wrong set offered changes none.
- **Japanese** is the shipped Noto Sans JP Bold, one character a cell, each dot on or off (on from 55% covered): 16 dots
  a side at even scales, which reads down to 鋳薔薇; 24 at scale 3.
- **The colours** are full white, red and green at the board's 5 bits a channel (0xf8), on black.
  GUESS: that the CV1000 boards' own check screens use exactly these; they were not measured.
- **Sockets.** A MAME file's name ends in its socket (ibarablk_u4 is U4), so the check names the socket and the file.
- **The gate's blank-picture test** (16 colours or more) cannot take a screen of three or four colours, so the steps that
  picture these screens report no `shot` and name their pictures in their notes. They read the picture back instead: the
  colours, every cell against the face's own dots, and the words and marks each screen must hold.
- **The gradient is gone everywhere.** While a game's art is still being cut its menus stand on the flat night colour
  they keep at their left edge.
- **The guide's ROM set page** is for a set chosen in the program. One given with `--rom` or `--game` was chosen before
  it opened, so the guide goes from Welcome to Screen to Controls.
- **Forgetting the last set** goes back to the no-set screen: cards with no game behind them have no art to show.
- **Start held.** Whether a press is Start or the menu is known only when it ends, so player 1's pad Start reaches the
  game as it is let go, for 6 frames (what the scenarios press it for), and never when it was held for a second. The
  keyboard's Start and player 2's go to the game as they are pressed. A Start still down from a menu counts for nothing
  until it is let go. With the hold turned off (Controls, System) player 1's pad Start is as it was.

## A ROM set zip inside another zip (the `zip-in-zip` task, 2026-12-21)

- **Sets are passed around wrapped.** The owner's Pink Sweets download (Pink-Sweets-Ibara-Sorekara_Arcade_EN.zip) holds
  one file, pinkswts.zip, stored, and that is the correct MAME set. `read_rom_set` now reads a zip, or a folder, that
  holds no file of any game's set (by name, or by CRC-32 where the zip gives it) but exactly one zip, at any folder
  depth, as that zip. A zip inside a zip is unpacked into memory (the whole inner zip: about 30 MB for Ibara), one
  in a folder is read where it is; nothing is written anywhere. Only one level is unwrapped.
- **What is remembered** is the path the player gave (the outer zip or folder), so each start unwraps it again.
  `RomSetResult::inner` names the zip read ("Ibara Arcade/ibara.zip"), and the ROM check, the guide's ROM set page and
  the game data panel say "Set found inside it: ..." once.
- **Several zips are not guessed between.** The check names the first four (one named for the game's MAME set first,
  so a MAME roms folder chosen whole names `ibara.zip`) and says what to give instead: for a zip, to unzip it and choose
  the game's MAME set; for a folder, to choose the set's zip itself (`kSeveralZips`); the files are left unread. An inner zip that does not open is `kInnerUnreadable`. A damaged
  file in the inner set is said as for any set, under the inner zip's name.
- **A Mac's leftovers do not count.** Zips a Mac makes carry `__MACOSX/._name.zip` beside each file; those are not
  zips and are not counted.
- **The game data panel's size** of a folder set counts its files at any depth (it counted only the folder's own,
  so a folder holding a zip a level down showed no size).

## Achievements only for the game the launcher started (the `ach-right-game` task, 2026-12-22)

- **What went wrong in 0.1.0.** The launcher opens one achievements session for the tile it started and keeps it for
  the whole run. The program, on a change of game in its own game select, shut the library down and started it again
  with the new game's list id (`rl_ach_set_info`), and went on firing. The library's SPEC.md, "The channel": "A `game`
  in `hello` that doesn't match the launcher's id is only noted in its dev log". The three lists share event names
  (`stage_1_clear`...) and board numbers, so Black Label's events unlocked Ibara's achievements and posted to Ibara's
  boards.
- **Nothing firmer than `--play` comes from the launcher.** Read in the library's source at the pinned commit
  (`sdk/src/rl_achievements.c`, `handle_line`, `load_list`; `docs/SPEC.md`): the launcher's messages are `list`
  (`achievements`, `unlocked`, `leaderboards`, `rich_presence`), `quiet` and `peek`. None carries a game id, and the
  library keeps none of the list but the memory rules it runs, which an events list does not have. `RL_SESSION` is
  only where to connect (`\\.\pipe\RecompLauncher-<session>` on Windows), with nothing in the library that reads a
  game from it. So the session's game is the one `--play` names: each tile's `args` in recomplauncher.json.
- **The rule now** (`app/src/achievements.h`). With `RL_SESSION` set, events, leaderboard values and the library's own
  frame (which reads the launcher and sends what waits) go to the library only while the game on the board is the
  `--play` game. The library is started once, with that game's list id, when that game is first on the board, and
  never handed to another. With another game on the board nothing at all is sent; with no `--play`, the library is
  never started. records.json under the launcher takes only the session game's earnings too. The program sends no
  earlier events (`rl_ach_event_earlier`) and no Now Playing line (`rl_ach_presence`) at all; anything it ever sends
  goes through the same gate (`Achievements::counts_for`). Test Mode (`RL_ACH_TEST`) follows the game being played,
  as before.
- **The player is told.** On first reaching another game's title menu in such a run, a panel over the title menu says,
  in the language in use, that achievements and leaderboards count only for the session's game in this session and
  that the other game earns them from its own tile; it stays ten seconds of the title menu's time and is not shown
  again in the run. The Records page of any other game says the same over its keys, and with no `--play` it says
  that achievements count when a game is started from its own tile.
- **How it is checked** (`app/src/ach_session_selftest.cpp`, `ach-session-game`). The self-test serves the named
  pipe itself, as the library's `tests/fake_launcher.py` does (hello answered with `quiet` and a `list`), and keeps
  every line. Each credit is played to its first game over with the ships in stock set to none and the score to
  999,000 once the ship is in play (`Machine::poke_work_ram`, the gadgets' lives and score), so the first life lost
  ends it quickly and the next points fire `score_1m`, an event all three lists have. Started for Ibara, Black Label's
  and Pink Sweets' credits then put no line at all on the pipe; Ibara's sends `boss_1`, `score_1m` and its score.

## The recompiler's blocks (the `recomp-blocks` task, 2026-12-22)

`runner/recomp/` (its README says what a block promises and how the proof works) makes SH-3 blocks into x86-64
machine code in memory with SLJIT (BSD-2-Clause, fetched at a pinned commit), from the ROM set the program was given;
nothing of a ROM or of the generated code is stored. The machine does not use it yet. Measured on the worker's PC
(16 logical cores, Windows 11, MSVC release build), 2026-12-22.

- **The proof.** `uv run python runner/recomp/check_blocks.py`: every scenario of the three games (`scenarios/`, 10,
  81,900 frames), in both timings, in pieces of 3000 frames, 8 at a time. Every run of every block reached was checked:
  the interpreter first on the live board (the accesses recorded), then the translated block from the same state on
  the recording; every register, the cycle count, the slice, the interrupt state, the cache timing's model and cache,
  and each access in order (size, address, data, cycle, PC) compared. Beside it the headless runner's own `Machine`
  played the same inputs, CPU and work RAM compared at the end of every frame. **No difference** in any of the 64
  pieces: 9,554,186,128 block runs checked, 62,477,629,844 instructions run by blocks (interpreter timing
  4,815,185,067 runs and 32,679,731,482 instructions; cache timing 4,739,001,061 runs and 29,797,898,362). 9,116 s of
  pieces (cache timing 6,000 s, interpreter 3,116 s), about 35 minutes on 8 cores.
- **Blocks** (sums over the pieces; each piece translates afresh from its first frame): interpreter timing 247,201
  blocks of 2,767,230 instructions, cache timing 192,841 of 2,150,412. 99.9% of them are in work RAM: the games copy
  their code there and run it from there.
- **Translated or handed.** Of the instructions in those blocks, 40 in each timing are handed to the interpreter's
  body, all STC Rm_BANK,Rn and LDC Rm,Rn_BANK; every other one is translated. Run: 80 of the 32.68 G and 80 of the
  29.80 G instructions blocks ran were handed (0.0000003%). The interpreter's loop ran 5,797,621 (interpreter timing)
  and 5,630,305 (cache) instructions outside any block, 0.018% of all: RTE, TRAPA, SLEEP, LDC SR, LDC.L SR, branches
  whose delay slot is one of those, and delay slots a slice's end cut from their branch. A first version handed DIV1,
  ADDV, SUBV, SHAD and SHLD over too: 7.6% of the instructions run in attract's first 60 frames (interpreter timing),
  11% in the cache timing; translated, those 60 frames proved in 4.7 s instead of 8.3.
- **Time to translate**: 38.6 µs a block on average in the interpreter timing, 65.9 µs in the cache timing (2.9-5.9 µs
  an SH-3 instruction: SLJIT's passes, and two page-protection changes per block). Played whole (the speed runs
  below), a long play translates 16,489-20,920 blocks (interpreter timing) or 11,708-23,283 (cache), 188,912-261,762
  instructions, in 0.43-1.0 s over its 5 minutes. In the cache timing the code model's walk is written out after
  every instruction, so its blocks are larger: Black Label's and Pink Sweets' long plays filled the 64 MB once (every
  block forgotten, then translated again as reached); no other run did, nor any piece of the proof. Those two were
  then proven again whole, one piece of 18,000 frames each in the cache timing, the flush included: no difference
  (824,076,793 and 882,320,726 block runs, 5.94 G and 5.38 G instructions).
- **Code written over.** A RAM block keeps a copy of its bytes and is compared with it before each run (`memcmp`,
  14.6 bytes on average in Ibara and Black Label, 11.5 in Pink Sweets; 9.55 G compares in the proof, about one per
  run); a write from inside a block to the block's own bytes, through a device (a DMA), or by a handed instruction that
  may write, makes it leave before its next instruction. None of the scenarios wrote over code once translated (0
  translations made again in every run), so the proof did not exercise that path.
- **Memory.** Never writable and executable at once: Windows `VirtualAlloc` + `VirtualProtect` (`PAGE_READWRITE` /
  `PAGE_EXECUTE_READ`) + `FlushInstructionCache`; Linux `mmap` + `mprotect`; macOS arm64 `MAP_JIT` with
  `pthread_jit_write_protect_np` and `sys_icache_invalidate`. Only Windows was built and run here.
- **Speed, block only**: one checked run in 64 timed again 4 times on its recording, the interpreter's loop against the
  machine code, the same instructions on the same replaying bus: interpreter timing 23.3 ns an instruction against
  8.7 (2.7x), cache timing 37.3 against 14.9 (2.5x); 4.06 G instructions timed. The replaying bus's own work on each
  access is in both numbers. The machine code reads and writes every SH-3 register in the CPU's state for each
  instruction, and makes every access as a call into `Sh3::read_*`/`write_*` and the bus (not profiled here).
- **Speed, whole play** (`check_blocks.py --speed`, one at a time, no other check running; the recompiler's machine is
  the proof's copy with the recording bus in between, passing through; the headless runner's `Machine` for the
  interpreter), frames a second:

  | Scenario (frames) | Interpreter timing: recompiler / interpreter | Cache timing: recompiler / interpreter |
  |---|---|---|
  | attract (900) | 172.9 / 121.2 | 66.3 / 58.3 |
  | attract-demo (9000) | 332.4 / 305.4 | 169.5 / 137.0 |
  | coin-start (3600) | 285.7 / 227.0 | 149.7 / 158.5 |
  | long-play (18000) | 297.8 / 234.9 | 181.8 / 146.8 |
  | blk-attract (3600) | 296.8 / 234.0 | 170.3 / 147.6 |
  | blk-coin-start (3600) | 308.9 / 235.2 | 153.0 / 115.9 |
  | blk-long-play (18000) | 285.6 / 262.5 | 178.9 / 150.3 |
  | pink-attract (3600) | 308.7 / 235.9 | 190.5 / 118.9 |
  | pink-coin-start (3600) | 257.4 / 200.8 | 139.1 / 103.2 |
  | pink-long-play (18000) | 317.4 / 282.7 | 203.8 / 195.8 |

  1.09-1.43x in the interpreter timing, 0.94-1.60x in the cache timing. The PC's owner may have been using it
  meanwhile, and single runs vary (coin-start's cache timing ran slower on the recompiler). The CPU is only part of a
  frame: the blitter, the sound chip and the bus are the machine's own in both (their share was not measured).
- The check's copies of the machine's loops (`stepper.cpp`, `play_machine.cpp`, the cache timing's opcode table
  `drc_ops.cpp`) are proven by the lockstep above in every frame of every piece (the frames before a piece's first are
  played by them alone, blocks off). A first lockstep compared the cache model's bytes, padding included, and differed
  at the first frame; compared by its saved state they are alike.

## What takes from the drop order (the `drop-order` task, 2026-12-22)

The owner, after playing Ibara and Pink Sweets: the next-item gadget was "either updating too slow or just wrong".
Read in each game's program (work RAM dumped by the headless runner, read with unidasm, callers found by their literal
pools), then counted in play: the runner's `--watch` on the order's place, the kill counts and the flags and kinds of
every item slot over a credit of 22,000 frames with the achievements' presses and a coin and Start every 300 frames
(`--cpu-timing cache`, the runner's clock), and the caller of each kind of item named by `--cputrace` of the frames it
came in (scripts under local/, thrown away); then in the program over a credit through the first boss of each game and
the owner's two replays (`next-drop-ibara`, `next-drop-blk`, `next-drop-pink`, `next-drop-replays`,
`app/src/drop_selftest.cpp`).

- **The spawn** (Ibara 0x0C06B730, Black Label 0x0C07CC00, Pink Sweets 0x0C082AB0) takes a code. Code 0 takes the order's
  next and moves the place on; any other code is that item, and the order is left alone. The place is the byte at
  `drop_place` + the value of the index byte (0x0C21CA15, 0x0C22E015, 0x0C3AE11C), which was 0 in every credit and 1
  in the title's demonstration. The gadget added 1 when that byte was not 0, which gives the same place for those two
  values; it now adds the value, as the spawn does.
- **Only two things give code 0.** Ibara's enemy death routine 0x0C06CB10 (called from the death handlers, e.g.
  0x0C0A1030; Black Label's 0x0C07DCE0), for an enemy that dies within 104 pixels of the playfield's middle across and
  more than 64 above its foot: one whose flags hold 0x04000000, an item carrier, takes from the order at once and sets
  the count to 0; any other adds one to the count (the byte at 0x0C27DFF4 + the index byte; Black Label 0x0C297A38), and
  the fifth takes from the order and sets it to 0. Black Label also takes on every kill while the long at 0x0C297498 is
  above 6 (read in the code only: the long went 0 to 3 in the credit, up as options were taken and to 0 as lives were
  lost; what it is was not looked for). Pink Sweets' 0x0C083AC0 counts at 0x0C453AAC + the index byte and the tenth
  takes, while the byte at 0x0C3B298C is 0 (0 in every credit seen); its carriers call 0x0C083CD0 with code 0 (traced at
  its call 0x0C083D66).
- **Everything else is a fixed code** (Ibara, each traced): the ship hit scatters its own level (4), options (13, 1) and
  bombs (5) through 0x0C06CC20 from 0x0C064A3A to 0x0C064B76; bonuses are code 7 through 0x0C06CC20 from 0x0C0A9F12;
  ground targets give pieces (2) and medals (3) through 0x0C06CE70 (flags 0xD0000010) from 0x0C0A0A7E and 0x0C0A7730;
  an enemy's part gives a medal through 0x0C06CD90 (flags 0xD0004000) from 0x0C07782E. Black Label's are the same
  routines at 0x0C07CD80, 0x0C07DE60 and 0x0C07DF30.
- **Counted over the runner's credits** (items after the coin):

  | | Items | From the order, as shown the frame before | Of them the last of the count / a carrier | From elsewhere |
  |---|---|---|---|---|
  | Ibara | 1,004 | 55 of 55, 1 more taken in the frame it came | 34 / 22 | 949: 607 bonus, 203 pieces, 66 options, 37 levels, 18 medals, 11 bombs, 7 more in a frame the order moved |
  | Black Label | 557 | 33 of 33 | 24 / 9 | 524: 279 bonus, 133 pieces, 47 options, 33 levels, 22 medals, 8 bombs, 2 more |
  | Pink Sweets | 89 | 22 of 22, 3 more taken in the frame they came | 11 / 14 | 67: 64 bonus, 2 options, 1 medal |

- **In the program** (each frame's reading of the panel against `drop_selftest.cpp`'s own reading of the game), four
  groups of the self-test, each a start of its own and under two minutes alone (80, 76, 92 and 104 s on the worker's
  machine; a first try that watched the other groups' credits and played the replays after the whole run put the
  self-test past the gate's time). Each credit has the achievements' presses, continued, fast-forwarded 24 board frames
  to a drawing; stage 1's boss's health is set to 2 once it has been fought 900 of the game's frames, and Pink Sweets'
  hits for a 1UP are set 700 frames after the coin and again after each 1UP (three times). Ibara's
  (`next-drop-ibara`, 6,934 frames of play, the boss from 7,221, beaten at 8,757), 341 items: 16 of 16 from the order
  shown the frame before (7 power, 6 medals, 3 options), 325 from elsewhere (215 bonus, 60 pieces, 32 options, 14
  levels, 4 bombs), the panel's order unchanged by each. Black Label's (`next-drop-blk`, 6,864 frames, the boss from
  7,154 to 8,501), 150: 23 of 23 (10 power, 9 medals, 4 options), 127 elsewhere (82 pieces, 19 bonus, 15 options, 9
  levels, 2 bombs). Pink Sweets' (`next-drop-pink`, 10,027 frames, the boss from 11,184 to 12,094), 15: 14 of 14
  with three 1UPs from the upper half (5 power, 5 medals, 1 option, 3 1UPs), 1 more taken in the frame it came, 1
  bonus. The owner's replays (`next-drop-replays`, 60 board frames to a drawing): Ibara's (ibara-20261221-160352,
  3,335 frames of play), 133 items: 13 of 13 from the order (6 power, 5 medals, 2 options), 120 from elsewhere (54
  bonus, 52 pieces, 9 options, 4 levels, 1 bomb); Pink Sweets' (pinkswts-20261221-160751, 7,096 frames of play), 38:
  18 of 18 from the order (9 medals, 7 power, 2 options), 20 from elsewhere (15 bonus, 4 options, 1 medal). In every
  frame of play the panel's place and kill count were the game's.
- **So the gadget was never wrong about the order, and claimed what the order does not give.** Its title ("NEXT DROP")
  and its settings line ("what the next item carrier drops") named every drop; 9 in 10 of the items in the owner's Ibara
  credit and half in Pink Sweets' came from elsewhere, and the order moved once every 256 frames of play there, so it
  looked slow and wrong. No reading was late: the panel reads after every board frame and draws the last. The place
  moved with no item seen only when the ship took it in the same frame (1 and 3 times above); the panel follows the
  place in that frame. No table was wrong.
- **Pink Sweets' 1UP is the spawn's** (0x0C082AB0, before it looks at the code): past 2,500 hits, in any mode but 3 (the
  byte at 0x0C4535F6), an item made higher than 0xA0 is a 1UP whatever its code, and the place does not move. So with
  the hits there the next item made in the upper half is the 1UP, carrier or not, and the order's next comes lower down.
- **The panel now** ("DROP ORDER", the Gadgets page's "Drop order"): the order's next item large, its place in the order
  in the title band (Full only: Compact's band has room for the title alone), the kills counted toward the next as pips
  beside it (5 or 10, the last ringed; all lit while Black Label takes on every kill; left out where the words on their
  line leave no room), a line saying who takes it ("CARRIER OR 5TH KILL", "CARRIER OR 10TH KILL"), and the items
  after it. With Pink Sweets' hits there: "1UP" and "TOP HALF", and under it "LOWER" and the order's item. Items from
  elsewhere do not touch it. Pictures (the panel as it was the frame before, over the board the frame after):
  `next-drop-<game id>-order.png` (before an order's drop), `next-drop-<game id>-other.png` (before another's),
  `next-drop-pinkswts-1up.png`.

## The self-test's groups, each under two minutes (the `short-groups` task, 2026-12-22)

- **Where the time went** (each start timed on the worker's machine, about eight groups at once; that machine ran the
  old `base` in 80 s where the task measured 67 s, so these numbers run high). The old `ach`: start 22 (outside the
  launcher) 52 s, 23 (Test Mode, the credit to stage 1's end) 155 s, 24 (Records page, 22's replay) 48 s, 25 (player 2)
  170 s. `session`: 89, 89, 88 and 34 s. `pink-ach`: plain 35 s, six ships 91 s, scripted 117 s. `blk-ach`: plain 40 s,
  scripted 113 s. `base`: starts 1 to 4, 30, 25, 21 and 3 s, though the other groups read nothing of them but Ibara's
  art cache and one line for `select`.
- **What a credit costs is the board, not the drawing.** Drawing 24 board frames per loop instead of 3 while a credit is
  fast-forwarded (as `drop-*` already did) took start 23 from 155 to 126 s and 25 from 170 to 128 s, mostly because
  `ach_tick` reads the game's texts once a loop. The other games' starts and the session's barely changed (113 to 119,
  89 to 92 s). Running the 1,560 frames of the boot behind the title menu at 24 a loop (up to the frame the board is
  held at) changed nothing measurable either, so it was left out. What helps is playing fewer frames in one group:
  splitting the starts apart.
- **Pacing does not change the machine.** The presses, the pokes, the tracker and `Eyes` all work frame by frame
  (before or after each board frame), so they are the same at any number of frames a loop. Only reads made once a loop
  could move: start 23 reads the score the game shows at the first game over. That loop now
  ends at the game over and the next few run one frame each, so it is read at the game over + 2, as before (before, the
  read came at + 2 to + 4).
- **The groups now** (seconds on the same machine, about eight at once): `base` 9 to 11 (its one start cuts Ibara's art
  into `selftest-art`; every other group copies it from there), `first-starts` 90 (the old `base`'s four starts,
  unchanged; `select` now waits for it as well, for its one line), `ach-off` 41, `ach-play` 115, `ach-records` 48 (after
  `ach-off` and `ach-play`), `ach-p2` 118, `blk-ach-plain` 87, `blk-ach` 85 (after `blk-ach-plain`), `pink-ach-plain`
  90, `pink-ach-six` 90, `pink-ach` 91 (after `pink-ach-plain`), `session-ibara` 106, `session-blk` 108, `session-pink`
  108, `session-none` 38. A later run on the same code, with the machine busier (`first-starts` 101, `pink` 130),
  took `ach-play` and `ach-p2` 145 each, `session-blk` 143, `session-ibara` 134, `session-pink` 126, `pink-ach-six`
  120, `blk-ach-plain` 116. The longest are `ach-play` and `ach-p2`: each plays one plain credit to stage 1's end, and a
  state loaded on the way would make that credit casual and the steps' "nothing was sent" true for the wrong reason.
- **Two starts still play the same credit.** `ach-off` (start 22) and `ach-play` (23) both play the achievements'
  presses from a fresh EEPROM to the first game over. They stay apart: 22 must run with no launcher variables from its
  first frame (the library is set up when the program starts), 23 in Test Mode from its first frame, and a state from
  one carried into the other would make the credit casual. They run side by side, so neither waits for the other.
- **Steps renamed or split, and where each check is now:**
  - `ach-session-game` became four steps, one for each start, each in its own group: `ach-session-ibara` (`--play
    ibara`), `ach-session-blk` (`--play ibarablk`), `ach-session-pink` (`--play pinkswts`), `ach-session-none`
    (RL_SESSION and no `--play`). Each checks what the old step checked of that start: it reached its end, the pipe
    was made, every hello named that game's list, set_info was given that id alone; the other games' credits sent
    nothing and were reported nowhere though the tracker saw their game over and an event; the session game's credit
    sent exactly what it reported, its score to leaderboard 1. With no `--play`: the pipe was never opened, set_info
    was never called, nothing was reported, though the tracker saw the credit's game over and an event.
  - `ach-other-game-said` keeps its name and its pictures, in the group `session-ibara`. Its check that the note is
    shown once a run (on the first other game reached only) covered all four starts. It now covers `--play ibara`;
    the same check for the other three starts is in `ach-session-blk`, `ach-session-pink` and `ach-session-none`
    (where no note may show).
  - `blk-achievements` was split. `blk-ach-plain` (its own group) now checks the plain credit, which `blk-achievements`
    used to check: it reached its first game over, reported what was due, each at its frame, the tracker saw exactly
    what was reported, and the test log holds each once and nothing else. It also checks the credit watched as a
    replay, which `blk-achievements` used to check: the tracker sees the same, nothing is reported, the test log and
    records.json stay the same. `blk-achievements` (group `blk-ach`) keeps the list, the scripted credit, the casual
    reload and the Records page, whose count of what was earned still covers both credits. It runs in a copy of the
    plain start's folder and reads that start's note of its credit (`selftest-plain.txt`).
  - `pink-achievements` was split the same way into `pink-ach-plain` and `pink-achievements` (group `pink-ach`). The
    credit with six ships, which `pink-achievements` used to check, is now `pink-ach-six` (its own group), with the
    same checks: the stage ends with six ships, one lost and not taken; the score passes the marks; from the first
    ship lost, no score mark, nothing for one credit, and the score is sent once.
  - Not renamed, only regrouped: `ach-outside-noop` (`ach-off`); `ach-list-valid`, `ach-score-sent`,
    `ach-stage-clear-fires` and `ach-casual-silent` (`ach-play`); `records-page` and `ach-replay-silent`
    (`ach-records`). That start runs in a copy of `ach-play`'s folder and holds the replay against the game over that
    `ach-off` noted in `selftest-ach-off/selftest-game-over.txt`. `ach-player2-silent` is in `ach-p2`. Every step of
    the old `base` is in `first-starts`, unchanged.
  - New: `art-cache-kept` (`base`). Ibara's art is cut from video RAM, every piece in the recipe, and the cache reads
    back every piece pixel for pixel.
## A faster board (the `fast-board` task, 2026-12-22)

The machine in `runner/` computes what it computed before, faster. Nothing in what it computes moved: on all three
long-play scenarios in both timings, the trace (RAM and picture hash of all 18,000 frames), the sound (`--wav`) and the
save states at frames 3000 and 9000 are byte for byte the old runner's (states: see the last point), and a state the
old runner wrote at frame 9000, loaded into the new one, plays on to frame 18,000 with the old trace's lines.

- **Where the time went** (measured on `scenarios/long-play.toml`, 18,000 frames, with temporary counters, the host's
  time stamp counter around each part, and a temporary sampling profiler that read the main thread's instruction
  pointer every millisecond; all thrown away):
  - Interpreter timing, 559 G host cycles in all: the trace's own CRCs 275 G (49%; 8 MB of work RAM hashed every
    frame, table-driven, about 2 host cycles a byte); everything inside the CPU's timeslices 261 G (47%), of which the
    blitter's lists 48 G (9%) and the sound chip 1.9 G (0.3%); the screen copy 2.6 G (0.5%); the scheduler loop the
    rest. Sampled: CRC 47%, the bus's `read16` (nearly all of it the instruction fetch, through a virtual call, the
    speedup check and the range checks) 12%, decode and dispatch through the nested switches 16%, the execute loop
    5%, data reads and writes through the bus 4%, the blitter's draw loops 8%, the scheduler's event search (`earliest`
    and the timers' `optional`s across files) 3%, on-chip registers 1%, the sound decoder 0.2%. 6.97 G SH-3
    instructions, about 30 host cycles each.
  - Cache timing, 767 G: CRCs 275 G (36%), timeslices 474 G. Sampled: CRC 33%, `run_until_cache`'s own work 19%, fetch
    12%, dispatch 6%, the cache model (`cache_access`, `access_penalty`) 5%, the recompiler's hash table
    (`std::unordered_map` lookups at every jump) 2.5%, the head checks 0.6%, the blitter 7%.
  - Waiting: the game's own idle loop (0x0C04A0AA-0x0C04A0B0 in Ibara) ran 90 M of the 6.97 G instructions (1.3%):
    MAME's speedup already suspends it for 10 us at a time; its 22 M spins cost about 2-3% in the scheduler's round
    trips. No other loop polls memory among the hottest: those are the game's copy and update loops (the hottest,
    0x0C0AEB0C-0x0C0AEB4A, 8%).
- **What was done, largest first** (each kept part stood for well over 5% of the time in the profile above):
  - The trace's RAM hash (`crc32.cpp`, `Machine::ram_crc`): the bulk of a buffer is folded with carry-less
    multiplication where the processor has it (x86-64 with PCLMULQDQ, checked at start-up; the tables otherwise), and
    work RAM is hashed as 2048 pages of 4 KB: the bus flags each page a write reaches (`Cv1kBus::ram_written`, also set
    by `poke_work_ram` and a state load), only flagged pages are hashed again, and the whole CRC is made from the pages'
    parts, the register carried over 4 KB of zeros being linear (`crc32_of_pages`). Checked against the bitwise CRC on
    40,000 random buffers and against the old traces. 275 G host cycles became about 6 G.
  - Direct memory (`sh3_bus.h`, `Sh3Bus::Direct`): the CPU reads and writes work RAM and reads the program ROM (within
    one 2 MB mirror) itself, big-endian as before; the speedup's 8 bytes, everything else and every access that falls
    outside take the bus's calls as before. The fetch, the recompiler model's head checks and its compile use it too.
  - Dispatch: MAME's nested decode switches are run once for all 65,536 opcodes at start-up into a byte per opcode
    (`decode`, `kOpTable`); each instruction is one lookup and one switch, calling MAME's bodies with MAME's arguments.
  - Cache timing: the recompiler-timing table packed into 16 bits an opcode; each compiled instruction keeps its decode
    beside it (`desc_info_`, made again from the compiled opcodes, not state), used when the opcode fetched is still the
    one compiled, so the decode does not wait for the fetch; the hash table of sequence heads open-addressed
    (`ShDrcCode::PcMap`; a state still lists it sorted by PC); the cache model's commonest case, a hit on the line used
    last in the first way with that tag, inline (`Sh7709sCache::access_penalty`; anything else goes to MAME's code as
    before).
  - The scheduler's event search (`Machine::run_frame`, `earliest`) reads the timers directly, inline, ties going to
    the first event in the same order as before: 1.07 and 1.09x in interpreter timing (Black Label, Pink Sweets; 4,000
    frames, each build run three times alternately, the best of each kept), 0.92-1.04 in cache timing (noise).
  - The blitter cuts each row to the video RAM once instead of testing each pixel (`draw_sprite`; the pixels outside
    were never written, and their sources are no longer read, which no one sees): 1.03-1.07x in interpreter timing
    (1.05 on average over four measurements as above), 0.92-1.00 in cache timing (noise). The two together measured
    1.07-1.10 in interpreter timing on all three games.
- **Left out** (under 5%): link-time code generation (1.00x cache timing, 1.02x interpreter on 4000 frames, taken in
  turn); skipping whole turns of the idle loop (its spins are 2-3% of the old time). The sound decoder is untouched.
- **States hold no uninitialised bytes now.** The old runner's states carried, in each sound channel, bytes no one had
  written yet (the decoder's arrays before its first frame, the output buffer past what was decoded), so two runs of
  the same build wrote states differing in 8 runs of 51 bytes; the sound never did. `mpeg_audio`'s and `Ymz770`'s
  constructors now zero them (marked "Not in MAME"). Compared with the old runner's states, the new ones differ only
  where the old held such bytes, and are zero there.
- **Frames a second**, one run at a time, 18,000 frames of each long-play scenario, trace, sound and two states
  written, the old runner and the new taken in turn on the same PC, twice on different days' loads (the same code both
  times; a third turn of the cache cases, in between, without the scheduler and blitter parts, gave 1.99, 1.95 and
  1.93). The PC had other work running throughout and the same build's speed moved by up to 25% from one run to the
  next (the old runner's quiet figures were 167 and 126 for Ibara), so the ratio of a pair is the figure to read:

  | Game | Timing | Before | After | Ratio |
  | --- | --- | ---: | ---: | ---: |
  | Ibara | interpreter | 129.9 / 134.5 | 380.7 / 376.7 | 2.93 / 2.80 |
  | Ibara | cache | 98.4 / 96.5 | 296.2 / 200.6 | 3.01 / 2.08 |
  | Black Label | interpreter | 157.7 / 142.5 | 405.2 / 386.8 | 2.57 / 2.71 |
  | Black Label | cache | 98.5, 88.2 / 92.2 | 196.2, 191.5 / 179.2 | 1.99, 2.17 / 1.94 |
  | Pink Sweets | interpreter | 141.5 / 94.4 | 416.3 / 253.8 | 2.94 / 2.69 |
  | Pink Sweets | cache | 100.5, 100.6 / 73.4 | 215.7, 218.9 / 154.2 | 2.15, 2.18 / 2.10 |

  Running each twice, alternately, over Ibara's first 4,000 frames and keeping each one's best gave 3.20 (interpreter)
  and 2.20 (cache); Ibara's cache 3.01 above is flattered by a slow turn of the old runner. **The interpreter timing is
  2.6-2.9 times as fast; the cache timing ends at about 2 (1.94-2.18 over the turns), Black Label's below 2 in two of
  its four turns, so the 2x target is met in the interpreter timing and only about met in the cache timing.** The
  cache timing does per instruction what the recompiler's generated code does (sequence bookkeeping, the cache model on
  every memory access and every group 0, 4 and 15 instruction) on top of the interpreter's work; a profile of the
  final build (Black Label, cache timing) puts 59% in `run_until_cache` with what it inlines (the dispatch's indirect
  jump 15%, the fetch 6%, the sequence bookkeeping after each instruction about 12%), the blitter's draw loops 15%,
  the cache model's misses 5%, the head checks 2%. Three further tries there were measured and dropped: the
  post-instruction switches as ordered tests (0.99), every cache hit taken inline (0.97), and one bit per compiled
  instruction saying that nothing follows it but the next (1.00-1.05).
## Linux (the `linux-build` task, 2026-12-22)

- **One source.** The same tree builds with MSVC, with GCC 12 and with Clang 15. What only Windows has sits beside
  its other-system part behind `#ifdef _WIN32` (and `__APPLE__` where macOS differs from Linux): the update check's
  request (`update.cpp`), the self-test's start of the program (`run_program` and `this_program` in
  `release_check.cpp`), the fake launcher of the session self-test (`ach_session_selftest.cpp`), the data folder
  (`data_dir.cpp`). `cpu_time.cpp`, `power_on_clock.cpp` and the file reads had their other part already. In CMake,
  `/W4 /utf-8` stay MSVC's; GCC and Clang get `-Wall -Wextra`, and the machine `-ffp-contract=off`, the same rule as
  MSVC's `/fp:precise` (GCC contracts `a*b+c` into a fused multiply-add by default where the target has one; the
  sound decoder's double arithmetic must stay in source order). winhttp, advapi32 and bcrypt stay `if(WIN32)`; the
  `WIN32` keyword of `add_executable` means nothing to CMake elsewhere. What GCC refused, and the fix: `app/src`
  given with `-I` made the program's `strings.h` stand in for the C library's `<strings.h>` (which `<string.h>`
  includes), so GCC and Clang get `-iquote app/src` instead; `std::chrono::clock_cast` is not in GCC 12's library
  (nor libc++), whose `file_clock::to_sys` does the same; a `constexpr` local a lambda used by reference is now
  `static constexpr`.
- **The build** (`packaging/linux/build.py`, `packaging/linux/Dockerfile`). Docker Desktop, an Ubuntu 22.04 image
  (glibc 2.35) with GCC 12, Clang 15, Ninja, CMake 3.31.6 from PyPI (22.04's own is 3.22) and the headers SDL's back
  ends build against; the tree mounted read-only, the build in `build/linux/<compiler>/`, at most 8 jobs under
  `nice`. SDL 3.4.22 is linked statically as on Windows, with every back end a desktop or a Steam Deck needs loaded
  by SDL itself at run time: video x11, wayland (with libdecor) and kmsdrm; audio pipewire, pulseaudio, alsa and
  jack; hidapi with libusb; dbus, ibus and udev. The C++ runtime is linked in (`-static-libstdc++ -static-libgcc`).
  `ldd build/linux/gcc/RoseGarden`: `linux-vdso.so.1`, `libm.so.6`, `libc.so.6`, `/lib64/ld-linux-x86-64.so.2`:
  glibc alone, on every Linux; the newest glibc symbol version it asks for is GLIBC_2.35. The Clang 15 build
  (`--compiler clang`, into `build/linux/clang/`) builds and needs the same. The GCC build tried in an
  `archlinux:latest` container (what SteamOS 3 is made from; glibc 2.44): `ldd` finds the same four, its update
  check's request through Arch's `/usr/lib/libcurl.so.4` was answered 200, and its start with no ROM set (the self-test
  of the screen that asks for one) ended with 0.
- **Where files go.** The data folder: `--data`, else `RECOMPLAUNCHER_DATA`, else on Linux `$XDG_DATA_HOME/RoseGarden`
  (an absolute path; an empty or relative one is ignored, as the XDG specification says) or `~/.local/share/RoseGarden`
  (HOME, else the password database's home); macOS keeps SDL's `~/Library/Application Support/RoseGarden`. SDL's own
  `SDL_GetPrefPath` is not used on Linux: it reads an empty `XDG_DATA_HOME` before its first byte. The program's own
  files (assets, lang, the achievement lists) are found from SDL_GetBasePath, which on Linux reads `/proc/self/exe`:
  never the working folder. The self-test step `portable-paths` (every system) starts the program again as a process
  of its own (`fork` and `execve` on Linux, `CreateProcessW` on Windows) from an empty working folder with no ROM
  set, once for each way: on Linux `XDG_DATA_HOME` set, unset, and relative, `RECOMPLAUNCHER_DATA`, and `--data`
  with `RECOMPLAUNCHER_DATA` (on Windows `%APPDATA%` instead of the first three), each with a HOME (APPDATA) of the
  self-test's own. Each start reports the data folder it used and the folder it took as its own, that it found its
  fonts, both languages and the licence texts there and showed the screen asking for a set; the step checks each
  data folder was made by that start, and that nothing was written in the working folder.
- **The update check's one request on Linux** (`update.cpp`): libcurl, loaded at run time with `dlopen`, so the program
  links nothing for it: `libcurl.so.4`, else `libcurl-gnutls.so.4`, else `libcurl-nss.so.4`. A stock Ubuntu 22.04
  desktop has the first two (Ubuntu's `ubuntu-22.04.5-desktop-amd64.manifest` lists `libcurl4` and
  `libcurl3-gnutls`, 7.81.0); SteamOS is Arch, whose pacman needs libcurl.so.4. The names, the
  option numbers and the way are the achievements library's own (`rl_ra_http.c`). It asks GET
  `https://api.github.com/repos/dodontommy/rose-garden/releases/latest` with the User-Agent `RoseGarden/<version>`, no
  cookies and no credentials, redirects followed (as WinHTTP does), 5 s to connect and 15 s in all, TLS with the
  system's certificates; with no libcurl it asks nothing, as when offline. Tried once in the build image (Ubuntu
  22.04, libcurl-gnutls.so.4): GitHub answered 200 (5,958 bytes, release 0.1.1).
- **Achievements on Linux.** The library (RecompAchievements at the pinned commit, `sdk/src/rl_achievements.c`,
  `conn_open`) connects on Linux and macOS to a Unix socket whose path `RL_SESSION` gives (or `tcp:host:port`), where
  Windows opens the named pipe `\\.\pipe\<RL_SESSION>`; the rest is the same. The session self-test's fake launcher
  serves such a socket (in the temporary folder) on Linux, the pipe on Windows.
- **The self-test on Linux** (`uv run python packaging/linux/build.py --selftest build/linux/selftest --roms
  C:/Tools/mame/roms`). Each group runs in a container of its own from the image (`--network none`), at most 8 at
  once through the same machine-wide slots as `ibara smoke`, the ROM folder mounted read-only at `/roms`, the data
  folder a Docker volume made for the run and removed after it (no ROM or anything made from one lands in the tree or
  an image layer), the result merged into `build/linux/selftest/selftest.json` with the pictures beside it. No display:
  SDL's `offscreen` video driver and its `software` renderer, which draw real frames into memory, read back for the
  pictures as on Windows. The owner's replays (`next-drop-replays`), found as the program finds them run from the
  tree, a folder `_owner-replays` in the tree or above it, are mounted read-only and named by
  `ROSEGARDEN_OWNER_REPLAYS`. Run on 2026-12-23 against the final tree (this task's work on the integration branch
  with the short groups and the Next Drop steps), as a full `uv run ibara smoke` on Windows just before it:
  **Windows 131 steps, Linux 129 steps, 0 failed**. The two not on Linux are the Windows zip's:
  `manifest-valid` (it checks `recomplauncher.json` as packed in `RoseGarden-<version>-windows-x64.zip`; on Linux the
  build copies the same file beside the program, which `start-args-open-select` and `start-args-bad-set-said` start
  the program with, as the launcher would) and `release-zip-contents` (it unpacks that zip, reads its DLL imports and
  `.sha256`, and starts its `RoseGarden.exe` from a folder Windows' access list makes read-only). `build.py` fails
  if any other Windows step is missing or any step fails, if a step's picture is missing, smaller than 320x240 or has
  fewer than 16 colours (`ibara smoke`'s check), or if the program given no ROM set does not end non-zero. The Linux
  steps are the Windows list minus those two, name for name (`app/selftest-steps.txt`), `portable-paths` included.
  On Linux the files the program reads beside it (assets, lang, the achievement lists, the licences) and the
  launcher's manifest are copied by a rule of their own (`rosegarden-files`), remade when any of them changes, as the
  Windows zip's rule does there: a change to a lang file alone reaches the build folder without the program being
  linked again (tried: `app/lang/en.toml` touched, the next build ran that rule alone).
- **The same game on both.** `uv run python packaging/linux/compare.py local/selftest build/linux/selftest` reads both
  results step by step. 92 of the 129 notes are word for word the same, and those include every credit played from
  a scripted frame with nothing on the clock in it: the owner's own two credits played back as replays
  (`next-drop-replays`: Ibara's 3335 frames of play with 133 items, Pink Sweets' 7096 with 38, every drop where
  Windows has it), the Next Drop credits (`next-drop-ibara`, `next-drop-blk`, `next-drop-pink`: stage 1's boss and
  every item to it), the achievements (`ach-score-sent`: game over at frame 4584 with 65950;
  `ach-stage-clear-fires`: the boss beaten at frame 11880, stage 1 cleared at 12468; `pink-achievements`: game over
  at 4319 with 9260, a credit to its stage's end at 10942 with 3135140; `blk-achievements`: game over at 4696 with
  93710, stage 1 cleared at 8101 with 10240370; `ach-session-ibara`, `-blk`, `-pink`, `-none`: game overs with
  1030210, 1017240 and 1000650), their replays (`ach-replay-silent`: to frame 4584 with 65950), the gadgets
  (`gadget-boss-bar`: the boss beaten at 11880, score 149554 to 249564, a state of frame 7425 played again for 304
  frames the same;
  `gadget-rank-moves`, `gadget-medal-chain`, `gadget-item-order`, `gadget-bombs`: game over at 3615;
  `gadget-score-pace`: game overs with 16110, 41410 and 30200; `pink-gadgets`, `blk-gadgets`: every life, 1UP, drop
  and boss frame; `speed-gadget-tracks`), `blk-play` (coin at 1500, score 3600 at 2800), the sound
  (`loudness-equal`, `menu-sound-level`, `game-volume-trim`: the same dBFS to the hundredth, so the decoder's double
  arithmetic is the same with `-ffp-contract=off`), `sound-plays`, `rapid-fire-rate`, `fast-forward`, `slow-motion`,
  `frame-advance`, and every check of the screens before a ROM set. The 37 others differ in:
  - 11 by a path or a time of day alone: `/roms/ibara.zip` against `C:\Tools\mame\roms\ibara.zip`, `/` against `\`,
    file names stamped with the hour (`screenshot-native`, `game-data-panel`, `mame-import-roundtrip`,
    `play-arg-title`, `no-game-named-select`, `start-args-open-select`, `start-args-bad-set-said`,
    `blk-data-separate`, `pink-data-separate`, `portable-paths` (5 starts on Linux, 3 on Windows),
    `bad-romset-many-problems` (a 210-character path against 213).
  - 4 by what the wall clock measures: `idle-redraw` (after a key press Linux drew 7 frames in 0.3 s, Windows 1667:
    the software renderer composes a 1920x1080 frame in about 40 ms on one core, beside 7 other containers; both above
    the step's floor), `pace-by-clock` (602 frames in 10.011 s on Linux, 600 in 10.001 on Windows, the gadget's pace
    60.37 against 59.90, and the sound queued at the end), and the seconds `blk-card-ready` and `pink-card-ready` took
    to cut the other games' art while the cards were shown (8.5 and 19.5 s against 9.4 and 19.6).
  - 6 by a measure taken on a scaled or blended picture: `boot-picture` (the same frame 700, the same 71520 lit
    pixels; 472 colours on the screen against 417), `type-title-menu`, `title-menu-japanese` and `language-files` (the
    menu's words differ from the English by 8.8 against 8.9), `cards-even` (a card's picture against its game's art:
    1.3, 1.9 and 1.2 off against 1.1, 1.5 and 0.9; at most 6 allowed) and `rank-gauge-direction` (the same rank in
    work RAM, `00cf75b8`, its bar measured on the picture 25.69 px against 25.70: the bar's end is blended). SDL's
    software renderer scales with its own bilinear filter where Direct3D 11's GPU sampler filters on Windows; pictures
    drawn 1:1 or whole-number scaled are the same.
  - 13 by the board's frame a menu-driven credit starts at: `state-slots`, `state-exact`, `replays-page`,
    `replay-exact`, `pause-menu`, `display-rotated-90`, `display-crt-filter`, `display-side-art`, Black Label's
    `blk-state-exact` and `blk-replay-exact`, and Pink Sweets' `pink-play`, `pink-state-exact` and
    `pink-replay-exact`. These credits are reached through the guide and the menus, whose easing runs on the clock
    while the board runs behind them one frame a loop; a slower loop reaches the coin, or the pause, at another board
    frame (Pink Sweets' coin at 1500 on Linux, 1572 on Windows), so the credit is a different one. They differ between
    Windows runs too: in the seven Windows runs of this task (the gate's among them) `state-exact` saved at frames 3000
    to 3005, `replay-exact` ended at 3302 to 3307, Pink Sweets' coin went in at 1505 to 1572 and `pink-state-exact`
    saved at 2824 to 2892; on Linux 2987, 3289, 1500 and 2810 in the final run (2989 to 2990, 3291 to 3292, 1500 and
    2810 in earlier ones).
  - 3 by the 10 s on the clock inside the play gadgets' credit: `pace-by-clock` runs the board by the clock as for a
    player in the middle of the credit that `gadgets-full`, `gadgets-compact` and `cpu-timing-replay` go on with, so
    what follows is shifted by the frames those 10 s held (in the final runs 602 on Linux, 600 on Windows; 599 to 601
    in earlier runs of either): `gadgets-full` at frame 4504 against 4502, `gadgets-compact` 4505 against 4503, the
    first credit's replay played back exact to frame 4507 against 4505 (4504 to 4506 in earlier Windows runs, 4505
    and 4506 in earlier Linux ones), two frames later each, as the 10 s held two more. Their pace figures and the
    panels' difference from the screen without them (63.5 and 45.7 against 63.2 and 45.5) are the clock's. The second
    credit, with nothing on the clock, ends at frame 1862 on both.
  Each of these steps checks its own credit against itself (the state loaded back, the replay played to its end:
  RAM and picture hashes the same) and passed on both.
- **The pictures.** Of the pictures in both results, those that differ by more than text's anti-aliasing, each looked
  at, in the final runs: the gameplay pictures of the menu-driven credits above (`display-*`, `pause-menu`,
  `state-slots`, `pink-play`, the replays' end pages), `casual-mark` and the Replays page's last picture of that
  credit (other frames of the game: 12 to 64% of pixels over 8); the settings pages drawn over the paused game
  (`settings-*`, `screenshot-rebind`, `hold-start-pauses`: 20 to 32%: the same page over a different frame, dimmed,
  and on the Display page the preview of that frame); the scaled art (the game select at 1280x720, its cards: 4.9% of
  pixels over 8, 0.19% over 64, and 1.6% in `start-args-bad-set-said-1280x720`; `first-run-orientation` and
  `guide-skips-rom-page`'s preview of the title art, 0.84 and 0.87%; `first-run-welcome`'s art behind the page,
  0.41 to 0.59%, no pixel more than 25 off: the bilinear filter above, and the menus' check marks); and the screens
  that print a path (`bad-romset-*`, `zip-in-zip-*`, 0.34 to 0.93%: `/DATA/SELFTEST-RUN/...` where Windows prints
  `C:\USERS\...`). Every other picture is within 0.25% of pixels over 8, most within 0.03%: the game data panels and
  `*-wrong-set` (the set's path printed, 0.12 to 0.21%), `copy-fits` (0.145%: its pages' printed paths, scaled art and
  icons' blended edges), Pink Sweets' title menu over its scaled art (0.137%), and the in-play pictures of the
  scripted credits (`gadget-*`, `pink-gadgets*`, `blk-gadgets*`, `blk-play`, `cpu-timing-replay`, up to 0.243%), none
  of it in the game's picture: the panels' pace figure (the clock's) and the blended edges of their round and slanted
  shapes.
- **Its time.** The software renderer and 8 containers in Docker Desktop's VM make Linux's groups that draw much up
  to 6.3 times as long as Windows' in the final runs (first-starts 569 s against 90, gadgets 376 against 115, pace
  366 against 93, play-gadgets 153 against 32), those that mostly run the board about as long (session-none 33
  against 35, drop-replays 83 against 103); 8 to 569 s. `build.py` gives a group 4 times `ibara smoke`'s 900 s. The
  self-test's guard on one start was 240 s of wall clock: an earlier Linux run had a base start stopped by it, and a
  Windows gate run on a machine busy with other checks (its groups 1.1 to 3.8 times as long as
  in a full `ibara smoke` here: zip 47 s against 13, boss 241 against 147) had the boss start stopped at its
  script's stage 34 of 42, still playing. The 240 s are now counted on the start's own clock, the CPU its main thread
  (the loop, the board, the script) has used (`thread_cpu_seconds`, `SelfTest::spent_ns`): a script stuck on a stage
  while the loop and the board run on spends it as fast as the wall clock of an idle machine runs, so it is stopped
  at 240 s as before, while other work on a busy machine does not count. A start that uses no CPU and stands still
  (its script on one stage, the board on one frame) is stopped after 240 s of wall clock, and any start after 720 s
  of it. On SDL's software renderer the limit is 960 s (`selftest::start_limit_seconds`). The waits inside a start
  that give up before it is stopped (200 and 215 s of its 240) are on the same clock (`selftest::start_share_ns`). A
  hung start is still stopped and reported at its stage, with why; a slow one finishes. `portable-paths`' own start
  first had the phase number 46, which the Next Drop steps took on the integration branch meanwhile (the merged
  self-test ran the paths start's script in `drop-ibara` and the other way round); it is 90 now, away from the
  numbers tasks add one after another. One
  step failed on Linux and was fixed in the step, not the program: `bad-romset-many-problems` made its long path from
  the data folder's, 159 characters under `/data`, short of the 160 it means to show; its folder name is now
  lengthened to at least 200 characters of path. Clang 15 with GCC 12's library refused `json::Value` holding a map of
  itself, its special members declared in the class; they are now defined in `json.cpp`.

## The Linux release (the `linux-release` task, 2026-12-23)

- **What RecompLauncher asks of a Linux release** (its developer guide, "Releases that install cleanly", "Where your
  game writes", "AppImages", "Your AppImage has to run unpacked"; read from the owner's copy, not kept here): a
  tarball and an AppImage of the same folder, built once portably (an `ubuntu:22.04` container), each running from
  wherever it is unpacked; the system and processor in each file's name; `recomplauncher.json` at the top of the
  tarball and at the AppImage's root; one `start.program` entry per system, the first in the release made for the
  player's system running (`.exe`/`.cmd`/`.bat` on Windows, anything else on Linux); an `.AppImage` entry finds the
  installed AppImage under any name and, since the launcher never runs an AppImage but unpacks it with its own
  reader, starts its `AppRun` with `APPDIR` set and `APPIMAGE` unset; links inside the AppImage kept, relative and
  inside it; nothing written beside the program (`{install}/...`), only to `{data}`. So `start.program` is now
  `["RoseGarden.exe", "RoseGarden-x86_64.AppImage", "RoseGarden"]`: from the Windows zip the launcher runs
  `RoseGarden.exe` as before, from the AppImage its `AppRun`, from the tarball `RoseGarden`. Nothing else in the
  manifest changed; it holds to the pinned schema (commit 39e0b4fd6829).
- **The packing** (`packaging/linux/build.py --package`): `make_release.cmake -DSYSTEM=linux` stages the one
  folder with the Windows zip's rules (the same licence texts, MAME's holders read from `runner/`), with `RoseGarden`
  for `RoseGarden.exe`, no Microsoft runtime, and `packaging/linux/README.txt` (how to start each, where files go:
  `$XDG_DATA_HOME/RoseGarden` or `~/.local/share/RoseGarden`, or `--data`). `packaging/linux/package.py` (Python's
  standard library, in the container with no network) adds `licences/AppImage-runtime.txt`, writes the tarball
  (ustar, the folder at its top, `RoseGarden` 755, everything else 644, no links) and makes the AppImage with
  appimagetool 1.9.1 and the type-2 runtime of release 20251108 (`--runtime-file`, so appimagetool fetches nothing
  itself), zstd SquashFS, the AppDir being the same folder with `AppRun -> RoseGarden`, `rose-garden.desktop`,
  `rose-garden.png` (a rose curve drawn by `package.py`) and `.DirIcon -> rose-garden.png`. AppRun is a link, not a
  script: the program finds its files from `/proc/self/exe` (SDL_GetBasePath), which resolves the link to the
  folder's own `RoseGarden`, and needs no library path. Each tool and licence text is fetched once into
  `build/linux/tools/` and checked against its pinned SHA-256 on every use (`TOOLS` in `build.py`; the two binaries'
  sums equal the digests GitHub's API gives for those release assets). The base image is `ubuntu:22.04` by digest
  (`sha256:f8094bc5...`), the same in both workflows.
- **The AppImage runtime ships, and holds LGPL code.** The runtime at the head of the AppImage file is MIT, but its
  own licence says it links statically musl 1.2.5 (MIT), squashfuse 0.5.2 (BSD-2), zstd 1.5.6 (BSD), zlib 1.3.1, and
  **libfuse 3.15.0 under the LGPL 2.1** (versions from type2-runtime's build scripts at the tag). Every type-2
  AppImage made with AppImage's runtime carries it. Nothing of it is in the repository or in the program; it is only
  in the `.AppImage` file. Its texts (the LGPL's included) are in `licences/AppImage-runtime.txt`, and THIRD_PARTY.md
  names it with where its source is. For the owner to decide: if a release must hold nothing under the GPL family
  at all, the AppImage needs another runtime (none checked here) or is left out and the tarball alone shipped (the
  launcher installs the tarball when there is no AppImage).
- **The self-test's release steps on Linux** (group `release`, now on its own on both systems; `selftest_packaging.cpp`):
  `manifest-valid` reads the tarball's manifest (the AppImage's must be the same file) against the schema and the
  program; `release-zip-contents` unpacks the tarball with the program's own reader (gzip with its CRC-32 and size,
  ustar with each header's checksum, names that would land outside refused) and the AppImage by running it with
  `--appimage-extract`, then checks: the tarball's files exactly (nothing missing, nothing else, assets and lang as
  the build has them, the program the build's own, its mode 755 and nothing else executable); the AppImage's the same
  files byte for byte plus its four, its two links and nothing else, `AI\x02` at byte 8 (type 2); README.txt's Linux
  words; the program's ELF needs (DT_NEEDED: only glibc's own libraries, the x86-64 loader, glibc symbols no newer
  than 2.35); which `start.program` entry the launcher runs from each; each `.sha256` (one line, a line feed, the
  file's own sum, taken by a SHA-256 of the program's own on Linux); then each program started from an empty working
  folder as the launcher starts Ibara's tile (with a ROM set: start 7, the first start's guide, art cut, settings and
  EEPROM in the fresh data folder) or Play on the release with no set (without one: the screen that asks for one,
  reporting the data folder given and its own folder): the tarball's `RoseGarden`, and the unpacked AppImage's
  `AppRun` with `APPIMAGE` unset and `APPDIR`, `OWD`, `ARGV0` set as the launcher sets them. Each own folder is
  unchanged afterwards and the working folder still empty. On Linux the container runs as root, so the folder is not
  made read-only as on Windows: that it is unchanged is what is checked. Windows' step also now checks that the
  launcher runs `RoseGarden.exe` from the zip, and runs with no ROM set too.
- **The update check** names the release's file for this system (`release_file_for`, from the assets of GitHub's
  answer): the Windows zip on Windows; on Linux the tarball, or the AppImage when started through an AppImage's
  `AppRun` (`APPDIR` set), each the other Linux file when one is missing, never the Windows zip, nothing when the
  release has no file for the system. The dialog says "The download for this PC: <file>"; Open still opens the
  release page. Step `update-file-for-system` (group `first-starts`): the offer and the dialog's words, and ten
  choices from releases with some files missing.
- **Workflows.** `release.yml` keeps the Windows job's build and schema steps; its zip, and the Linux job's files,
  go to `publish-windows` and `publish-linux`, which share a concurrency group so one runs at a time: the first makes
  the draft, the other adds to it, each writing the notes from every `.sha256` the draft holds
  (`packaging/publish_release.py`). The Linux job (ubuntu-22.04 runner) runs `build.py --package --selftest` with no
  ROM set and checks the packed manifest with `jsonschema` against the pinned schema. `ci.yml` (by hand, or a push to
  `ci/**`) builds both and runs the steps that need no ROM set (`packaging/selftest_noroms.py`; on Linux in the
  container); it makes no release. Not run on GitHub from here: tried on this PC, the Windows no-ROM run (6 steps,
  0 failed) and the Linux one (6 steps, 0 failed). `build.py` now caps Docker's `--cpus` at the machine's count
  (GitHub's runners have 4; Docker refuses more). The containers run as root: on a Linux host (GitHub's runners, unlike
  Docker Desktop here) what they write in a bind-mounted folder is root's, and the host's user could not move the
  self-test's pictures out of the folders the program made, nor remove them. `build.py` gives each such folder back
  to its own user after the containers write in it (`give_back`: `chown -R` in the image; nothing to do on
  Windows), and `selftest_noroms.py` copies the pictures rather than moving them. Tried in the image: an unprivileged
  user's move out of a root-made folder was refused, and allowed after that `chown`.
- **Proof on this PC**, `uv run python packaging/linux/build.py --package --selftest build/linux/selftest --roms
  C:/Tools/mame/roms`: **132 steps, 0 failed**, every step of
  `app/selftest-steps.txt` (`release`: 20 s; the longest group, `first-starts`, 540 s). The files (`app/VERSION`
  0.1.1):
  - `RoseGarden-0.1.1-linux-x86_64.tar.gz`, 17,936,151 bytes, SHA-256
    `70951737a9634f8a452d3e8015e10b65f9d755f01660d8df807c9e813a088dac` (25 files);
  - `RoseGarden-0.1.1-linux-x86_64.AppImage`, 18,295,288 bytes, SHA-256
    `8d3bc2b13f6406c60b7cad4230bbe2255bd195693e2b8b0b1ea119c6008975d0` (the same 25 and its 4).

  The times in both are the build's, so each packing has its own sums (`package.py` takes `SOURCE_DATE_EPOCH` for them when it is set; not tried). `ldd` of the
  packed program, unpacked from the tarball in the build image (`-rwxr-xr-x`, 11,828,624 bytes): `linux-vdso.so.1`,
  `libm.so.6 => /lib/x86_64-linux-gnu/libm.so.6`, `libc.so.6 => /lib/x86_64-linux-gnu/libc.so.6`,
  `/lib64/ld-linux-x86-64.so.2`; the newest glibc symbol it asks for, GLIBC_2.35. On Windows, `ibara smoke --only` with the groups
  `first-starts`, `release` and `packaging` passed with the manifest's new `start.program`.
## The log file on Linux (the `linux-log` task, 2026-12-23)

`log-file` (`app/src/run_log.cpp`) was merged without ever being built for Linux. What was wrong there, and why:

- **It did not compile with GCC.** In `note_modules()` the struct handed to `dl_iterate_phdr` had a member `keep`, the
  same name as the lambda it points to (`decltype(keep) *keep;`), which GCC refuses and MSVC never saw (it is in the
  Linux branch). The member is now `add`.
- **The null write at the stage menus ended on SIGABRT: the compiler did it, not the handler.** The self-test's
  fault was `int *volatile nowhere = nullptr; *nowhere = 42; std::abort();`. Only the pointer was volatile, so the
  store through it was ordinary, and GCC 12 at -O2 deleted it as a dead store: `abort()` is a builtin that never
  returns and reads no memory, so nothing could see what was written. The object file shows the volatile load of the
  pointer followed straight by `call abort` (`objdump -dr` of `run_log.cpp.o`, `stage()`'s cold part). So the start
  really aborted, and the handler logged that correctly: "fatal signal 6, SIGABRT, at libc.so.6+0x968ec" is glibc's
  `pthread_kill` under `abort()`. No thread was left joinable (that would go through `std::terminate`, whose handler
  logs first) and the handler does not turn one signal into another. The store is now volatile too (`volatile int
  *volatile`), so no compiler can drop it. The log now reads "crash: fatal signal 11, SIGSEGV (a bad memory access), at
  RoseGarden+0x83627, touching 0x0; the start had reached: menus" with GCC (`addr2line`: `stage()`; the instruction
  there is `movl $0x2a,(%rax)`), and the same with Clang at its own offset, and the start ends by signal 11. The
  handler keeps the system's own handling (`SA_RESETHAND`, then the signal raised again: the exit is by the signal,
  and a core dump stays possible; only the self-test's crashing children set `RLIMIT_CORE` to 0).
- **After std::terminate, the C++ runtime's own words came after the crash line: the program was wrong, not the
  step.** libstdc++'s default terminate handler, which ours calls on after writing its line (as it should: the system's
  own handling follows), prints "terminate called without an active exception" on stderr. stderr goes through the log's
  pipe, so that came in as a "printed on stderr" line after the crash. MSVC's runtime prints nothing there, so Windows
  never showed it. The crash line should be the log's last (it is where a reader looks, and it already says what the
  exception was, with its `what()`). Now nothing is logged once a crash line is written: those words still reach the
  stderr there was, but not the log. Turned around, a real crash's own words printed *before* it (glibc's "free():
  invalid pointer" or "stack smashing detected" ahead of its `abort()`) must not be lost to that. So each handler
  first waits, at most 300 ms, until the pipe's thread has logged what it was given (Linux: the pipe empty by
  `FIONREAD` and the thread not busy, seen twice 1 ms apart; both are safe in a signal handler). On Windows only the
  thread's busy flag is read: `PeekNamedPipe` on the reading end of the C library's pipe (made for synchronous use)
  waits behind the thread's blocking `ReadFile` on it. Tried that way first, it hung both crashing starts of the
  self-test until their 120 s were up.
- **The exception out of the start** was right on both: `App::run`'s caller catches it and ends with the error line
  ("error: the program stops on an error: ...", exit 1). It is no crash, so no handler is involved, and the program's
  own "RoseGarden: ..." line on stderr is not logged a second time.
- Run on 2026-12-23 against the final source: the groups `log`, `log-crash`, `first-starts` and `packaging` passed on
  Linux built with GCC 12 (72 steps, 0 failed), on Linux built with Clang 15 (72 steps, 0 failed, a run of its own
  after the last change to `run_log.cpp`) and on Windows (74: with `manifest-valid` and `release-zip-contents`).

## macOS (the `mac-build` task, 2026-12-23)

**Nothing of this was built or run on a Mac here.** This PC is Windows; it cannot run Apple Clang, `lipo`,
`codesign`, `ditto`, `otool` or `plutil`, nor start a Mac program. Every Mac-only line (the `__APPLE__` branches, the
`APPLE` parts of `app/CMakeLists.txt`, `make_release.cmake -DSYSTEM=macos`, `packaging/macos/build.py`, the macOS
jobs of both workflows, the self-test's Mac release step) was written from Apple's and SDL's documentation, and no
Mac compiler has seen any of it yet. The proof is the macOS job of `ci.yml` on GitHub's `macos-15` runner (Apple Silicon), then
the owner's own Mac. What was run here, on 2026-12-23 against the final source: on Windows, `ibara smoke --only
release packaging first-starts log` (74 steps, 0 failed; `update-file-for-system` now with the Mac cases, 17 of 17
choices right); on Linux in the container built with Clang 15, `build.py --package --selftest` with no ROM set (6
steps, 0 failed: the tarball and AppImage checked with the new `start.program`), the build with no warning in any file
this task changed (`mac_release_steps` is compiled on Linux too, so its C++ at least compiles; what it asks of
macOS's tools is not run); `packaging/macos/icon.py` (plain Python), whose icon was looked at.

- **The build.** `packaging/macos/build.py` configures with `CMAKE_OSX_ARCHITECTURES=arm64;x86_64` and
  `CMAKE_OSX_DEPLOYMENT_TARGET=13.0` on the command line (the top `CMakeLists.txt` is not this task's to change), so
  SDL3, built from source and linked statically as on the other systems, is universal too, with its Metal renderer
  and CoreAudio. `app/CMakeLists.txt` warns when the deployment target is unset or newer than 13.0. The program is a
  `MACOSX_BUNDLE`: `packaging/macos/Info.plist.in` (bundle id `io.github.dodontommy.rosegarden`, both version keys
  from `app/VERSION`, `NSHighResolutionCapable`, `LSApplicationCategoryType` `public.app-category.arcade-games`,
  `LSMinimumSystemVersion` 13.0), the icon, and the program's own files (assets, lang, legal, achievements) copied by
  the build into `Contents/Resources`, which is what `SDL_GetBasePath` returns inside a bundle (SDL3's
  documentation), so `program_dir()` finds them with no Mac-only code.
- **The icon** `RoseGarden.icns` is drawn at build time by `packaging/macos/icon.py`, calling the Linux icon's
  drawing in `packaging/linux/package.py` (one drawing, not a copy), set inside the 824-of-1024 body Apple's icon
  template leaves, at the ten sizes of an `.icns` (16 to 1024, PNG in each). `icon()` took the inset as a new argument;
  with none it draws the AppImage's icon byte for byte as before (compared here).
- **Data folder**: `~/Library/Application Support/RoseGarden` (from `HOME`, else the password entry's home), unless
  `--data` or `RECOMPLAUNCHER_DATA`; the order of those is the other systems'. Step `portable-paths` has its Mac case.
- **The update check** uses `/usr/lib/libcurl.4.dylib`, macOS's own, loaded at run time as on Linux. The release file
  for this Mac: `-macos-arm64.zip` on Apple Silicon (by `hw.optional.arm64`, so the Intel app run by Rosetta 2 still
  offers the arm64 zip), the x64 zip when there is no arm64 one; `-macos-x64.zip` alone on an Intel Mac; never a
  Windows or Linux file. Step `update-file-for-system` checks these choices on every system (they are plain
  functions of a file list and the system).
- **A Mac's words.** Two strings differ on a Mac (`on_this_system` in `strings.h`): the update dialog's
  `update_file_mac` ("The download for this Mac") and the Display page's `window_mode_note_mac` (Option+Return or
  fn+F11; SDL reads Option as Alt, so the program's Alt+Enter is Option+Return there, and F11 needs fn on a Mac's
  keyboard). `update-file-for-system` checks the dialog draws this system's whole line, and on every system that
  both languages' Mac strings say Mac and its keys, not PC or Alt. `fullscreen_note` also names F11 or Alt+Enter, but
  no screen shows it, so it has no Mac version.
- **Achievements.** The RecompAchievements SDK reaches the launcher on macOS the way it does on Linux, a Unix socket
  at the path the launcher gives; its README says it builds for macOS. It sends with `MSG_NOSIGNAL`, which older macOS SDKs do
  not define (GUESS: whether the runner's SDK does was not seen); `app/CMakeLists.txt` defines it as 0 for the SDK's
  build when `sys/socket.h` lacks it. A write to a closed socket would then end the program by SIGPIPE, so on macOS
  `main` ignores SIGPIPE; the SDK's `send` then fails as on Linux. Not run: no launcher on a Mac here.
- **The log file** names macOS's version (`kern.osproductversion`), the processor (`machdep.cpu.brand_string`), and
  says when the Intel app runs under Rosetta 2 (`sysctl.proc_translated`); a crash gives the address in the program
  (dyld's images, the `__TEXT` segment's end; `__pc` on arm64, `__rip` on x86_64).
- **Two zips, not one universal app.** The launcher's guide picks a release's file by the words in its name; it reads
  `arm64` for ARM and takes x64 for Intel, so `RoseGarden-<version>-macos-arm64.zip` and `-macos-x64.zip` each hold an
  app thinned to one architecture (`lipo -thin` from the universal build). Nothing in the guide needs a universal
  app, and each zip is about half the size. Each app is then cleared of extended attributes, signed ad hoc
  (`codesign --force --sign - --timestamp=none`: Apple Silicon starts nothing unsigned) and verified
  (`codesign --verify --strict`). Not notarized: `packaging/macos/README.txt` and README.md tell a player to
  Control-click, Open the first time, or Open Anyway in Privacy & Security on macOS 15, and that the launcher needs
  none of it.
- **`ditto -c -k` without `--keepParent`.** The task names `ditto -c -k --keepParent`, which puts the packed folder
  itself at the top of the zip. The guide wants the app at the top of the zip with `recomplauncher.json` beside it,
  as `README.txt` and `licences/` are in the other releases, so the staging folder's contents are packed (ditto
  without `--keepParent` stores the folder's children at the top); ditto still keeps links, modes and the
  signature's files, and `--norsrc --noextattr --noacl --noqtn` leave out `__MACOSX/` and `._` entries.
- **`start.program`** is `["RoseGarden.exe", "RoseGarden.app", "RoseGarden-x86_64.AppImage", "RoseGarden"]`: the
  guide's order puts the app before the AppImage; the Windows zip still runs `RoseGarden.exe` and the Linux files
  theirs (the self-test's `manifest-valid` checks which entry runs from each release).
- **The self-test's release step on a Mac** (group `release`, `mac_release_steps` in `selftest_packaging.cpp`):
  `manifest-valid` reads the arm64 zip's manifest (the x64 zip's must be the same file); `release-zip-contents`
  unpacks both with `ditto -x -k` and checks for each: exactly the files wanted (the app's program, Info.plist, icon,
  `_CodeSignature`, `Contents/Resources` the same as the built app's, the top files, the licences), no links, the
  program executable, ten Info.plist values (`plutil -extract`), `codesign --verify --strict` and an ad-hoc signature
  with the bundle id, `lipo -archs` the zip's one architecture, `minos 13.0` (`otool -l`), every linked library under
  `/usr/lib/` or `/System/Library/` (`otool -L`), the README's Mac words, the launcher's entry `RoseGarden.app`, each
  `.sha256`; then starts each app this Mac can run (the native one, and the Intel one through Rosetta 2 on Apple
  Silicon when it is installed; the CI jobs install it) with no ROM set, checks the folder it reports as its own is
  the app's `Contents/Resources`, and starts the native one once more with a fresh `HOME` and no `--data` to see
  `~/Library/Application Support/RoseGarden` made and used. The Windows and Linux steps are unchanged.
- **Workflows.** `ci.yml`'s `macos` job (macos-15) installs Rosetta 2, builds (`build.py`), runs the recompiler's
  proof on its own programs (below, the `mac-ci` task), then `build.py --selftest` on the runner's own display, and
  keeps the pictures, `package-apps.txt` (what lipo, otool and codesign say of each zipped app) and the zips.
  `release.yml`'s `macos` job builds and runs the self-test the same way on a tag, checks the staged manifest with
  `jsonschema` and each `.sha256` with `shasum -c`; `publish-macos` adds the two zips and their sums to the same draft
  release, in the publish jobs' concurrency group. (This task ran them with `--offscreen`, SDL's offscreen video and
  software renderer as the Linux container runs; that cannot work on macOS, below, and the option is gone.)

### What has run on a Mac (the `mac-ci` task, 2026-12-23)

Still nothing on this PC: the runs below are GitHub's, read from the conductor's report of the first `ci.yml` runs on
the `macos-15` runner (Apple Silicon, with a display of its own) on 2026-12-23.

- **The build, at the first try.** Apple Clang built the universal program, the bundle and the `.icns`; the release step
  thinned, signed and zipped an app for arm64 and one for x86_64.
- **No run with no display.** With `--offscreen` (`SDL_VIDEO_DRIVER=offscreen`) no start could open a window: "cannot
  open a window: Could not initialize OpenGL / GLES library". SDL3's offscreen video makes its windows through EGL,
  which macOS does not have, so on a Mac there is no display-less run; `--offscreen` is gone from
  `packaging/macos/build.py`, and both workflows run the Mac self-test on the runner's own display, the window hidden as
  on Windows.
- **Such a start looked well.** A start under `--selftest` that could not open its window (or its renderer, or SDL)
  returned 1 to `run_selftest`, which did not look: it wrote an empty `selftest.json` and exited 0, so only the steps
  the CI script asks for by name showed that nothing was tested. Now `App::init_sdl` returns why, the start records it
  in the self-test's shared log (`SelftestLog::start_error`), and the self-test ends with exit 3 (or the start's own
  failing code) and prints "the self-test could not start the program: ..." on stderr. `packaging/selftest_noroms.py`
  keeps what each start prints and fails a start that exits non-zero or reports no step, naming the end of what it
  printed (the Linux container's run passes it the same).
- **On the display, all 6 steps that need no ROM set passed**, and both apps started from their unpacked zips: the arm64
  one natively, the x86_64 one through Rosetta 2.
- **The recompiler on arm64.** `ci.yml` now runs `ibara-recomp-check --written-over` and `--forms` in both CPU timings
  after every system's build (`packaging/recomp_check.py`); both programs are made up in the check (no ROM bytes, and
  with no `--rom-dir` the board holds blank ROMs neither reads). On the Mac the universal `ibara-recomp-check` runs
  natively (`arch -arm64`: SLJIT's arm64 back end, the `MAP_JIT` mapping switched by `pthread_jit_write_protect_np`,
  `sys_icache_invalidate`) and its x86_64 half through Rosetta 2 (`arch -x86_64`; `mmap` and `mprotect`), and each run
  must say it ran on that host (`host: arm64`, `host: x86-64`). `--written-over` alone reaches about 20 instruction
  forms (moves, adds, a compare, BT, BRA, BSR, RTS and the stores that write code), too few to say anything of the arm64
  translation, so `--forms` (`runner/recomp/every_form.cpp`) runs every SH-3 integer form the translator makes machine
  code for (151 forms: 135 it translates and 16 it hands to the interpreter; every branch with other instructions in its
  delay slot; delay loops that branch to their own start; long pieces of random register-only instructions over all 16
  registers, for the host-register allocation), each in 4 pieces with other registers, immediates and displacements,
  cached and uncached addresses, its operands loaded from 16 words a random-number generator fills anew each pass (from
  full 32-bit values down to 0 and -1). On this PC (x86-64) 8 frames make about 990 passes in the interpreter timing and
  510 in the cache timing (13.3 M and 6.8 M instructions run in blocks, every block run proven), in about a second each,
  with no difference; a fault planted in SWAP.B's translation (its high half's mask) was found on the 29th checked run.
  `--written-over` runs one frame in CI (its default three took 238 s to prove in the cache timing here, one 28 s;
  `packaging/recomp_check.py`'s four runs together 36 s). Whether the arm64 runs pass is for the first `ci/` push of
  this task to say.
- **`MAP_JIT` and a notarized app.** No entitlement is used: the apps are signed ad hoc without the hardened runtime,
  under which `MAP_JIT` needs none, and the app does not use the recompiler yet (only `ibara-recomp-check` does). A
  later notarized app must be signed with the hardened runtime (`codesign --options runtime`, a Developer ID
  certificate, `notarytool`), and for the recompiler it would then need the `com.apple.security.cs.allow-jit`
  entitlement for the arm64 `MAP_JIT` mapping; the x86_64 half's `mmap` + `mprotect` to executable would need
  `com.apple.security.cs.allow-unsigned-executable-memory` instead, or `exec_memory.cpp` would map with `MAP_JIT` on
  x86_64 as well and need only `allow-jit` (from Apple's Hardened Runtime documentation; not tried).
- **Not run on a Mac yet:** a game with its ROM set (the self-test's groups that need one: `build.py --roms DIR` runs
  them; no runner has the sets), a real display with sound and pads (the self-test opens no sound device and plays with
  a virtual pad, and which renderer SDL chose on the runner was not reported: the owner's Mac); the Intel app on a real
  Intel Mac (only through Rosetta 2); the achievements socket with the launcher on a Mac; the update check's request
  from a Mac; Gatekeeper's first open of a downloaded (quarantined) app, which the README describes from Apple's support
  pages; the release workflow's macOS and publish-macos jobs.

## The recompiler made fast (the `recomp-fast` task, 2026-12-23)

`runner/recomp/` (its README says what a block now promises) computes what it computed before, in less of the CPU's
time. Measured with `ibara-recomp-check --speed --profile` on the three long plays (18,000 frames each), **cache
timing**: the recompiler on the check's copy of the machine loop (`play_machine.cpp`; the recording bus out of the way,
the picture made at vblank as `Machine` makes it, no trace hashing), then fast-board's interpreter (the headless
runner's own `Machine`) in the same process. A temporary sampling profiler (`profiler.cpp`, kept as `--profile`) read
the play thread's instruction pointer every millisecond and weighed each sample by the cycles the thread ran since the
one before; the parts are named from debug symbols (`ibara-machine` was compiled with `/Z7` for these runs only). **The
CPU's share** is everything but the blitter, the sound chip, the bus and devices, and the frame loop, as a share of
the thread's own CPU time (`GetThreadTimes`). Worker's PC, 16 logical cores, Windows 11, MSVC release; the owner was
using it throughout, and the same build's figures moved by up to 25% from run to run.

- **Before** (the merged tree; the three plays run side by side, one slot each):

  | Game | Recompiler: fps, CPU s | Interpreter: fps, CPU s | Whole | CPU |
  | --- | --- | --- | ---: | ---: |
  | Ibara | 356.7, 37.4 (74% of 50.5 s) | 292.1, 50.4 (82% of 61.6 s) | 1.22x | 1.35x |
  | Black Label | 343.1, 38.8 | 287.0, 50.9 | 1.20x | 1.31x |
  | Pink Sweets | 382.0, 33.7 | 339.1, 41.5 | 1.13x | 1.23x |

  Where Ibara's recompiler frame went (% of the thread's time): the engine between blocks 18 (looking up the block,
  9; starting it, 7), comparing each RAM block's bytes before its run 5 (889 M `memcmp`s, 15.6 GB, one per run), the
  blocks' own machine code 16, called from blocks: the interpreter's accessors 12, the recompiler's helpers 8 (the
  icache update 4.6), the cache model 6, the code model's checks 4 and jumps 4; the blitter 18, devices 4, the frame
  loop 3, sound 1. 890 M runs of 7.7 instructions, 6.84 G instructions. Every register went to and from `Sh3`'s
  fields in each instruction, and every access was a call.

- **What was done, largest first.** Gains are Ibara's within-run CPU ratio unless named; single runs on the busy PC
  (±5% or more), so the small ones are within the noise:
  - *The rewrite of the block and the engine*, measured together (1.35x to about 2.65x): SH-3 registers held in host
    registers across a block, written back at exits, links and handed instructions, and held across device accesses
    (a device reads none of them; the proof poisons them on every recorded access); work RAM read and written by the
    machine code itself, its page flags set as the bus sets them, a write over code found through a byte per 128
    bytes; the cache model's hit on the line used last and the icache's tick inline (the model's layout checked at
    start, `cache_layout.cpp`); links: a block jumps into the next through a cell of its own, checked in machine code
    (target, generation, the target's RAM epoch), the engine asked only when the cell fails; RAM blocks compared only
    when an epoch says RAM may have changed unseen, instead of before every run. The figure then was understated: see
    the measurement's own fix below.
  - *The epoch moves only where RAM can change unseen*: a write to the DMA controller's registers (not every device
    write: the proof checks on every recorded access that no other device access wrote RAM), and of the instructions
    handed over or run outside blocks, those that may write (`may_write`, decoded exactly; was every instruction).
    Links not through the hash table keep their cell while the code model grows (their target does not depend on it).
    RAM compares in the long play 31.7 M to 6.2 M; 2.65x to 2.72x.
  - *Delay loops looped in place*: a small block that branches back to its own start and reaches nothing outside the
    CPU is emitted a second time as a loop with its registers held, the link checks made once on entry. Ibara's six
    copies of `NOP; DT R9; BF/S; NOP` alone ran 23% of all instructions. 2.78x to 3.01x.
  - *The jump cache, in the machine code*: Pink Sweets' long play took 32 M engine lookups, 26 M of them to a
    register's target (RTS, JSR @Rn), whose cell holds one target. The engine keeps its answers by target (the same
    terms as a cell), and the machine code reads that table itself and refills its cell before asking the engine. In
    `Engine::link` alone it gave little (Pink Sweets 2.82x to about 2.85x); read by the machine code, 2.85x to 3.16 and
    3.23x (both normalised by board cycles, below).
  - *Small ones*: a cache hit on a line not used last inline as well (its LRU bytes moved as `cache_access` moves
    them; 2.72x to 2.76x); before an icache update, no line lookup when nothing since the last one in the block could
    have touched the model (2.76x to 2.78x); the links counted from the budget instead of a count per link.
  - *The measurement's own fix*: with `--speed` the check still made its checker, which bounds a chain to 16 links
    for the proof, so the timed recompiler went back to the engine every 16 links (68.3 M engine runs in Ibara's long
    play; 18.6 M after). Play has no bound. Black Label 2.72x to 3.08x on that alone. Figures before it understate the
    recompiler.
- **Tried and dropped**: the epoch moved by every device write and every instruction run outside a block (31.7 M RAM
  compares; replaced by the rule above); link cells emptied by any compile into the code model (replaced by the two
  generations); a first jump cache read by the machine code that did not refill the cell (163 M links in 1,500 frames
  of Pink Sweets then took the slower path; fixed). **Left out**: running a delay loop's passes in one step (exact
  would need each pass's icache tick: precharge and write-back counts); the cache model's misses in machine code
  (they are MAME's model, 9-11% of the recompiler's time now; the machine code would copy it, so they stay calls).
- **After** (the final build; each play twice, the two runs of a pair one after the other in one process):

  | Game | Recompiler fps | Interpreter fps | Recompiler CPU s | Interpreter CPU s | Whole | CPU | CPU per board cycle |
  | --- | --- | --- | --- | --- | --- | --- | --- |
  | Ibara | 576.0 / 557.1 | 258.9 / 248.6 | 17.6 / 17.9 | 55.7 / 57.7 | 2.24x / 2.24x | 3.16x / 3.23x | 3.29x / 3.47x |
  | Black Label | 565.4 / 641.9 | 210.4 / 286.6 | 17.3 / 15.7 | 67.2 / 49.8 | 2.69x / 2.25x | 3.88x / 3.17x | 3.42x / 3.19x |
  | Pink Sweets | 582.1 / 701.2 | 262.7 / 240.4 | 16.3 / 13.5 | 52.1 / 54.6 | 2.21x / 2.80x | 3.20x / 4.03x | 3.12x / 3.02x |

  "CPU per board cycle" divides each play's CPU cycles by its blitter, sound and bus cycles, the same work in both,
  so that a run slowed by the PC's other work counts less: Black Label's first interpreter run and Pink Sweets'
  second ran on a slower machine (board 71 G cycles against the recompiler's 63 and 53), and their plain ratios
  flatter the recompiler. **The CPU's share is at least 3x as fast as fast-board's interpreter in all three long
  plays, cache timing: 3.16-3.88x in plain ratio, 3.02-3.47x per board cycle; Pink Sweets' 3.02 is the thinnest.**
  The whole frame is 2.2-2.8x as fast: the blitter (now a third of the recompiler's time) is the machine's own.
- **Where Ibara's recompiler frame goes now** (% of 31.4 s): the blocks' machine code 37 (6.84 G instructions, about
  1.7 ns each, every access's cache model check and every icache tick inline), the cache model's misses 11, the
  helpers 3 (the miss's call), the engine 2 (18.6 M runs, 9.2 M lookups, 4.1 M jump cache answers), the code
  model's checks and the stepper under 1; the blitter 33, devices 7, sound 1, the frame loop 1.5. 853 M links;
  6.2 M RAM compares (121 MB) instead of 889 M (15.6 GB).
- **The proof** (`check_blocks.py`, now at most 8 runs at once, each holding a slot, at low priority): what it
  compares is unchanged, plus: a run goes on through links (16 at most) and the interpreter follows the same blocks;
  only device accesses are recorded and compared (plain RAM is live), and every 4 KB page of RAM either run wrote is
  compared byte for byte; around each recorded device access the registers a block holds are poisoned and checked;
  a device access other than to the DMA controller that writes RAM is a difference; a difference is located by link
  count first, then by cutting the block. Its own programs (`written_over.cpp`, no ROM bytes) write over translated
  code from inside the block, from another block and by a DMA, in both timings. On the final code, every scenario in
  both timings in pieces of 3000 frames, and the three programs in both timings: **66 of 66 runs without a
  difference**. Interpreter timing 385,666,318 checked runs (a run now follows up to 16 links: 4.43 G links), 32.68 G
  instructions; cache timing 363,793,392 runs, 4.50 G links, 32.26 G instructions; 37.5 M and 41.4 M links answered by
  the jump cache; 11,054 s of pieces, a little over an hour on the machine's slots. The programs that write over
  code: 912,401 and 620,742 runs checked. Four deliberate faults put in while working, and taken out, were all found:
  an ADDI off by one (the linked block named), a code write not reported, a device write not reported (the DMA's), an
  extra cycle on a loop's back edge.
- `uv run ibara check` passes (19 of 19) on the final code: the machine is untouched.
- **Proven on Linux too**: the same files build with GCC (`packaging/linux/build.py`), and `ibara-recomp-check` there
  finds no difference over 2,500 frames of each of the three long plays, in both timings.
- **The proof no longer moves the epoch itself** (review): it used to call `ram_changed()` after every 64th checked
  run (the block-only timing, on by default) and after every run the machine code stopped early, so every RAM block
  was compared again within a few dozen runs and play's long trust in an unchanged epoch was never tested. Now the
  timing is opt-in (`--time-every`, default 0), and after an early stop the checker marks only the blocks over the
  bytes the interpreter's instructions past the stop changed, and those its runs translated (`Engine::ram_written`).
  The proof reports its own epoch moves (`checker_epoch_moves`): 0 in every run. After the change, 600 frames of
  attract, blk-long-play and pink-long-play in both timings, and the written-over programs: 8 of 8 without a
  difference. With the code map's marking taken out on purpose, the written-over programs fail in both timings.

## The games on the recompiler (the `recomp-play` task, 2026-12-23)

The machine runs its CPU on the recompiler when asked, and computes what the interpreter computes.

- **How.** `ibara::Machine` takes a CPU engine (`ibara::CpuEngine`, `runner/machine.h`): when it has one, its frame
  loop calls the engine's `run_until` where it called `Sh3::run_until`; nothing else in the machine changed.
  `ibara::recomp::use_recompiler(machine)` (`runner/recomp/machine_engine.h`) gives it the recompiler's `Engine` on the
  machine's own CPU, bus, ROM and RAM, or returns false and leaves it on the interpreter where the system refuses
  executable memory. The machine tells the engine of a poke (the epoch moves on), of a state loaded (every block
  forgotten: they were made for the code model and RAM before it) and of each frame's start (below). The engine is not
  state. `ibara-headless --engine interpreter|recomp`, the interpreter by default, so every case of `ibara check` runs as
  before (19 of 19 pass on the final code).
- **RoseGarden** runs on the recompiler where the system gives it executable memory, and on the interpreter, silently,
  where it does not. settings.toml's `[game] cpu_engine = "auto"` (the default) or `"interpreter"` chooses; there is no
  menu entry. System > About says under the version which runs the board ("Runs on the recompiler: ...", "Runs on the
  interpreter, as settings.toml asks (cpu_engine).", or "Runs on the interpreter: this system does not let the
  recompiler make code. The game is the same, only slower."), and the log file says it once per start. Every board the
  program plays on takes it: a credit's, a restart's and a replay's (the copy of the machine that cuts the menus' art at
  a game's first start, on a worker thread, stays on the interpreter).
- **The proof** (`runner/recomp/prove.py`): every scenario of the three games (10), in both timings, played by
  `ibara-headless` on each engine side by side (at most 8 runs at once, each holding a slot, at low priority), each
  frame's work RAM CRC, picture CRC and sound CRC (`--sound-trace`, the samples the speaker got in that frame) compared;
  the first frame that differs would be named with what differs. Then each engine plays the second half again from the
  state the other saved at the middle, and must give the first run's lines. On the final code: **20 of 20 runs the same
  on both engines, and from each other's states**, 163,800 frames on each engine. A replay is the inputs from power-on
  with the clock and EEPROM it started from (`app/src/replay.h`), and holds nothing of the engine: these runs from a
  scenario's inputs are exactly a replay's playback, so a replay recorded on one engine plays on the other to the same
  frames; the program's own replay steps (first-starts' `replay-exact` and pink's `pink-replay-exact` among those run
  here) pass with the program now on the recompiler.
- **No hitch.** Translating is fast on average (25-35 us a block, 13,000-18,000 blocks in a long play, 0.4-0.5 s in
  all) but comes in bursts: the first frames of a game, the frame a credit starts (new code), and the frame after the
  code memory (64 MB) filled and every block was forgotten. Before the fix, Pink Sweets' long play (interpreter timing)
  had a frame of 56 ms at frame 13,762, 54 ms of it translating, right after the code memory filled; its cache timing
  a frame of 30 ms. The fix: at most 3 ms of a frame is spent translating (`Engine::set_translate_budget`, given at
  each frame's start by the machine's engine); past it no block is translated or linked to in that frame, and the
  interpreter's loop runs that code, as it runs anything the engine has no block for, until a later frame translates
  it. What is computed is the same (the proof above ran with it). After it, no frame after boot spends more than
  3.1 ms translating, in any long play, either timing. The code memory comes close to full in a long play (53-63 MB
  of the 64 after 18,000 frames, 3.4-4.0 KB of machine code a block; none of the six filled it with the budget on, the
  blocks starting at other places than before), so a longer session fills it and forgets every block now and then;
  the refill is spread over frames the same way. (The engine's `flushes` count is 1 in each cache-timing play: that is
  the empty table it forgets when it first sees the cache timing, not a full memory.)
- **Frames a second**, the machine alone (`--speed-out`: `run_frame` only, no trace hashing, no files), each long
  play's 18,000 frames, one run at a time holding one slot, two turns with the engines' order swapped; worker's PC
  (16 logical cores, Windows 11, MSVC release), quiet this time (the two turns within 1%). The interpreter is the one
  `fast-board` left (nothing since changed it). Longest frame: of the frames after boot (frame 601 on), and of all
  (boot included), in ms, with the frame.

  | Game | Timing | Interpreter fps | Recompiler fps | Ratio | Longest after boot, interpreter / recompiler | Longest of all, interpreter / recompiler |
  | --- | --- | ---: | ---: | ---: | --- | --- |
  | Ibara | interpreter | 572 / 571 | 1175 / 1174 | 2.05 / 2.06 | 5.5 (3441), 6.3 / 4.7 (1508), 4.8 | 17.9 (18), 17.4 / 13.0 (5), 13.1 |
  | Ibara | cache | 309 / 309 | 706 / 712 | 2.29 / 2.31 | 10.6 (3746), 13.9 / 7.2 (1507), 7.5 | 13.3 (452), 13.9 / 12.6 (96), 12.3 |
  | Black Label | interpreter | 574 / 572 | 1142 / 1146 | 1.99 / 2.00 | 6.7 (16124), 5.0 / 4.9 (1494), 4.6 | 17.8 (22), 17.7 / 13.9 (16), 13.0 |
  | Black Label | cache | 304 / 304 | 674 / 677 | 2.22 / 2.23 | 12.3 (611), 11.9 / 7.1 (1507), 7.3 | 12.3 (611), 12.5 / 15.1 (111), 15.2 |
  | Pink Sweets | interpreter | 642 / 639 | 1162 / 1156 | 1.81 / 1.81 | 8.0 (8253), 7.7 / 8.0 (1508), 7.7 | 18.4 (19), 17.5 / 18.1 (44), 18.1 |
  | Pink Sweets | cache | 359 / 360 | 749 / 753 | 2.09 / 2.09 | 52.3 (755), 14.2 / 5.7 (7938), 5.7 | 52.3 (755), 14.2 / 20.4 (98), 20.6 |

  No frame after boot took longer than the board's 16.7 ms on the recompiler, in any of the 12 runs; the interpreter's
  52 ms at Pink Sweets' frame 755 came in one turn of two (the PC's, not the machine's: the other turn's longest there
  is 14 ms). The longest frames of all are boot's (frames 5-111, the game unpacking itself from the NAND), on both
  engines; the recompiler's there carry its first 3 ms bursts of translating. Side by side, 8 runs at once (prove.py),
  the recompiler's longest after boot was 7.4-15.4 ms.
- **The target: twice the interpreter as `fast-board` left it.** Met in the cache timing, which players use (2.09-2.31x
  on all three games), and in the interpreter timing for Ibara and Black Label (2.00-2.06x). Pink Sweets in the
  interpreter timing is 1.81x: there **the CPU is no longer most of the time; the blitter is**. Where the time goes
  now (`ibara-recomp-check --speed --profile` on the same plays, the machine's own functions named from debug symbols
  built for this measurement only; the profiled play is the check's copy of the frame loop with the same engine, % of
  the play thread's CPU time):

  | Game | Timing | Engine | s | CPU | Blitter | Bus and devices | Sound | Frame loop | Other |
  | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
  | Ibara | cache | recompiler | 25.7 | 56.2 | 32.4 | 7.0 | 1.3 | 1.1 | 1.9 |
  | Ibara | cache | interpreter | 57.8 | 81.0 | 14.6 | 3.1 | 0.5 | 0.6 | 0.1 |
  | Ibara | interpreter | recompiler | 15.4 | 28.4 | 52.9 | 11.6 | 1.9 | 2.2 | 3.0 |
  | Ibara | interpreter | interpreter | 28.7 | 63.7 | 27.6 | 6.0 | 1.0 | 1.5 | 0.3 |
  | Black Label | cache | recompiler | 26.9 | 56.3 | 33.5 | 5.8 | 1.2 | 1.3 | 2.0 |
  | Black Label | interpreter | recompiler | 16.2 | 29.4 | 52.4 | 10.4 | 1.8 | 2.8 | 3.2 |
  | Pink Sweets | cache | recompiler | 24.8 | 50.2 | 38.4 | 5.5 | 1.0 | 1.6 | 3.2 |
  | Pink Sweets | interpreter | recompiler | 15.8 | 27.8 | 54.5 | 9.3 | 1.7 | 2.3 | 4.5 |
  | Pink Sweets | interpreter | interpreter | 26.7 | 59.1 | 33.0 | 5.4 | 0.9 | 1.3 | 0.3 |

  "CPU" is the blocks' machine code, the engine, the helpers, the cache model, the code model, the interpreter and
  translating, whether called from blocks or not; "Blitter" the blitter's work wherever it is called from (mostly from
  a block's write to its registers, which runs a display list). In the interpreter timing the CPU is under a third of
  the recompiler's frame and the blitter over half, the same work on both engines (8.7 s of Pink Sweets' 15.8 s, 8.8 s
  of the interpreter's 26.7 s); in the cache timing the CPU is still about half, and of it the blocks' machine code is
  37% of the frame and the cache model's misses 11%. The next gain is the blitter's draw loops (`Cv1kBlitter::draw`
  and what it inlines), then the cache model's misses; neither is the recompiler's.
- **The self-test**: `engine-same` (the group of the same name, about 30 s): each game's credit, scenarios/long-play's
  presses, from power-on to 3,000 frames after the coin at 1500, cache timing, both engines side by side (the three
  games at once), every frame's work RAM, picture and sound alike, the score the same at the end (Ibara 16,110, Black
  Label 29,810, Pink Sweets 9,340) and above 0; then each engine plays the second half again from the state the other
  saved at frame 3000, alike. `engine-fallback` (its own group, about 15 s): the program started with executable memory
  refused by the recompiler's test switch (`refuse_exec_memory`) runs its board on the interpreter, a credit played
  600 frames from its coin moves on and scores, and About (reached from the pause menu) says so; the same start without
  the switch runs on the recompiler and About says so; with `cpu_engine = "interpreter"` the interpreter, and About
  says it was asked for. With the program on the recompiler by default, every other group runs on it too
  (first-starts' states and replays, the gadgets' speed meter and drop-pink's pokes among those run here: all pass).
- **Linux**: `packaging/linux/build.py --selftest --only engine-same engine-fallback` builds with GCC 12 in Ubuntu 22.04
  and both pass there (the recompiler's `mmap`/`mprotect` memory; 27 s and 97 s, the latter drawing with SDL's software
  renderer).
- **SLJIT ships now**: its BSD-2-Clause text is in THIRD_PARTY.md (shown on About, and copied into the release's
  `licences/`). Since 0.2.0 (the `release-0-2-0` task) it also has a file of its own there, `licences/SLJIT.txt`, the
  `LICENSE` of the fetched commit (`packaging/make_release.cmake`, `-DSLJIT_LICENSE`, by default
  `BUILD_DIR/_deps/sljit-src/LICENSE`), in the Windows zip, the Linux tarball and AppImage and the Mac zips; the
  self-test's `release-zip-contents` requires it on each system and that it is SLJIT's text (its name, its author's
  and the binary-redistribution clause).

## Choosing the screen (the `screen-picker` task, 2026-12-23)

- **One small interface reads the screens** (`app/src/displays.h`, `ScreenList`): the program's own reads SDL
  (`SDL_GetDisplays`, each one's bounds, usable bounds, desktop mode, content scale, refresh and name); the self-test
  hands `Options::screens` a made-up set instead. Under `--selftest` with no set given, the program sees one made-up
  1920 x 1080 screen, so no group ever depends on the PC's screens, and its hidden window is only ever *asked* to move
  (the asks are recorded and logged; `place_window`, which calls SDL, is skipped).
- **Numbering**: screens are numbered left to right by their bounds' x (then y), from 1, whatever SDL's display ids or
  the system's own numbering are. The row's words are "2: LG ULTRAGEAR, 2560 x 1440", the size the desktop mode's
  pixels (a 3840 x 2160 screen at 150% is "3840 x 2160", not its 2560 x 1440 of points).
- **settings.toml** keeps `[display] screen = "auto"` or `"chosen"` with `screen_name`, `screen_width`,
  `screen_height`, `screen_x`, `screen_y` (pixels, place = the bounds' top left). Finding it again: the screens of that
  name; one is it; of several the nearest place wins, the same size first. When two or more had the name as it was
  chosen, `screen_same_name` says how many; with fewer of that name connected, only one at the place remembered is it
  (with two alike and the chosen one off, the other is not taken for it). A name no screen has is "not connected":
  the program opens as Automatic, keeps the choice on disk, and the row says "DELL P2419H (not connected)" until another
  is chosen. SDL's display id is never written (it changes from start to start). A screen whose name is empty is shown
  as "Unnamed screen" and remembered by size and place.
- **The next start** creates the window on the chosen screen (`SDL_WINDOWPOS_CENTERED_DISPLAY(id)` in the creation
  properties, sized to fit that screen's usable area), still hidden; it goes full screen there before
  `SDL_ShowWindow`, so nothing appears on another screen first.
- **Moving**: windowed keeps its size if it fits the new screen's usable area (less 40 px for a title bar), else 3/4 of
  that area (at least 960 x 540 where there is room), centred; borderless full screen covers the screen's bounds;
  exclusive asks the closest mode of the new screen to its desktop size and refresh. Leaving full screen before moving
  to another screen and syncing (`SDL_SyncWindow`) is what makes Windows move it rather than snap back.
- **Sharp picture and speed on another scale or refresh**: the window is high pixel density and the canvas is the
  renderer's output size in pixels, read again each frame, so a move between 100% and 150% screens redraws at the new
  pixel size; the board's frames are paced by the clock and the sound queue, not by the screen's refresh, so a 144 Hz
  screen plays at the board's 60.024 Hz like a 60 Hz one. A screen's mode or scale changing under the window re-asks
  the same mode on it ("resized" in the log).
- **Unplugged**: on `SDL_EVENT_DISPLAY_REMOVED` (any display event re-reads the list) the window goes to the primary
  screen in the mode it had, a credit in play pauses (the pause menu), and a note says where it went; the choice on disk
  is untouched, so the next start (or choosing it again) goes back. Plugged in again, nothing moves by itself. A keep
  question pending for a screen that goes away goes back at once. With Automatic the screen the window is on is read
  (`SDL_GetDisplayForWindow`) before each loop's events: once SDL has dropped a display, it names the nearest one left
  for a window that was on it, so asking afterwards would never see the window's screen gone.
- **The log** says `screen: chosen 4: DELL P2419H, 1920 x 1080 at 6400,0, 60 Hz; used ...` at start and at each
  choice, and `window: <mode> on screen ... (why)` at each move; names only, no serial number (SDL's display name is
  the monitor's model name from EDID; the serial is not in it).
- **Wayland** does not let a program place its window: there full screen on the chosen screen works
  (`SDL_SetWindowFullscreenMode` with that display's mode, or the borderless full screen SDL puts on the window's
  display after the centred-display position is asked), but a window goes where the compositor puts it, whatever
  position is asked. The program asks the same way there and does not say anything about it on screen.
- **The self-test**: `screen-picker` (its own group, about 10 s), four made-up screens with two "DELL P2419H" told apart
  by place, English and Japanese pictures of the row, of the row saying "not connected", and of the keep question
  (`screen-row-*.png`, `screen-keep-*.png`, `screen-picker.png` on one sheet).

## A screen that stands upright (the `tall-screen` task, 2026-12-23)

- **When it is upright**: the menus take the upright layout when the screen is taller than wide (`Ui::draw`,
  `tall_`); their unit is then `min(W/1080, H/1920)` instead of `min(W/1920, H/1080)`, so a 1080 x 1920 screen has the
  1080p unit and every word is as large as on a wide screen as high as that one is wide. In play the room is above and
  below the game when the game leaves more room across its height than its width
  (`h > w && h - game_h > w - game_w`, `ScreenLayout::bands`); a screen only a little taller than wide
  (1000 x 1100 with Fit) keeps the room beside the game, as wide, and says "no room" for the gadgets there. Each frame
  reads the screen's size again, so a window resized across the square lays out again at once; the page, its tab and
  its selected row are the Ui's state, not the layout's, so they stay.
- **The game's own frame is never covered**: the gadgets go in rows in the band above (the left column's) and below
  (the right column's), at a scale between W/1920 and W/1440, Full then Compact, then crowded Compact; once one does
  not fit, it and all after it are left out, so those shown are the first in today's order, and the Gadgets page says
  so in the upright words. The band above keeps a strip at its right for the marks (fast-forward, slow, casual, replay)
  and the program's notes in play (`marks_place`), so they cover neither the game nor a gadget; a replay's title gives
  its date a line of its own there and a hint wraps, so nothing leaves the strip.
- **Full in the bands, by arithmetic**: a Full gadget is 400 wide at 1080p, so at the least scale (W/1920) five take
  5 x 400 x W/1920 = 1.04 W plus margins, more than the screen's width, and a second row needs 2 x 306 x W/1920 (the
  speed meter's height) = 0.32 W, more than a 9:16 screen's band (0.22 W). So with the five play gadgets the band below
  has by default, Full does not fit on any 9:16 screen and the page says "not enough room for Full"; with up to four a
  band (or two above, two below) it does, at about 0.64 on 1080 wide. Making Full smaller than W/1920 would put its
  words below the size they have on a wide screen of the same width, so it is not done.
- **The art in the bands** (`compose_band_panels`): the sky at a whole-number scale wider than the screen, cut where the
  band is; never stretched. The silhouettes are a layer of their own (`SidePanelArt::fig_px`), standing on the band
  below only while no gadget does (the gadgets' rows fill that band, and the figures would be hidden behind them).
- **The menus' backdrop upright** (`Ui::draw_backdrop`): the words run across the whole width from the top, so the
  night veil lies over all of it (0.70 at the top to 0.80 at 48% of the height, 0.80 below), as over the words' side
  of a wide screen; the rose shows through but the headings and first lines read against it.
- **Turned picture**: rotation 90 or 270 on an upright screen fits the game across the width (1080 x 810 on a 1080 x
  1920 screen); the bands then hold art only and the gadgets are off, as with a turned picture on a wide screen.
- **The board's own screens** (ROM check, no set, reading) keep their character grid: 53 columns at least, so on 1080
  wide the dots are 2 screen pixels, as on a 1080-wide wide screen; their lines stand at the top and the keys at the
  foot, as on the board, with the night between.
- **Wide screens unchanged, and how that was compared**: before any change, the groups `first-starts select gadgets blk
  pink screen-picker blk-gadgets pink-gadgets ach-records rank-gauge` were run twice and their 181 pictures kept
  (`local/baseline`, `local/baseline2`); after the change the same groups ran and every picture was compared pixel for
  pixel with both (Pillow, `ImageChops.difference`). 122 were identical to both. Of the 59 that differ from one or
  both, 58 also differ between the two runs before the change (the game's frames behind a menu, gadgets reading a
  running game, a replay's end, a time saved). The last, `first-run-welcome.png`, differs from both by the sky
  standing exactly 1 px to the left (checked by shifting it): the
  sky settles into place over 2.4 s after the art is cut, and the picture is taken 70 frames after the art job reports
  done, a job on its own thread; `copy-fits/first-run-welcome.png`, the same page at a fixed time, is identical.
- **The self-test**: `tall` (about 15 s) pictures every page, dialog, message screen and first-run step on a 1080 x 1920
  screen in English and Japanese with each entry selected (`tall-pages/`), plays a credit and checks the game with
  full, compact and no gadgets (no gadget over the game or another, all inside a band, no words over the game, the
  game's pixels the same with and without them), the marks in their strip (fast, casual; a replay's with its date and
  slow play's in English and Japanese), Full in the bands with four gadgets, a crowded band on 1080 x 1800 (one row:
  4 of 8 shown, the first in order, the plan saying so), the silhouettes only in a free band, a turned picture,
  2160 x 3840 and 800 x 1280, and resizing across the square with Settings open. `tall-blk` and `tall-pink` do the
  pages and the play for Black Label and Pink Sweets with their own looks.
## The self-test on a Mac (the `mac-selftest` task, 2026-12-23)

On the owner's Mac (M4, macOS 26.2, Apple Clang; `ibara mac`) the board computes what it computes on the PC: all 20
runs of `runner/recomp/prove.py` (the 10 scenarios in both timings), 163,800 frames, gave the same work RAM, picture and
sound. The self-test with the three games' sets passed there but for three steps, in each of which the program was
right and the step's rule too narrow, because the credit its script played went another way than on Windows and Linux
(the same way at each run on the Mac).

- **Why the credits went another way: the order of a call's arguments.** The presses most scripted credits use
  (`ach_play_held`, the `Presses` sequence in `app/src/ach_selftest.cpp`: blk-gadgets', pink-gadgets', the
  achievements' and six-ship credits, drop-*, the versus groups' second credits) drew each stick press's start and
  length from one generator as two arguments of one call, `hold(dir, t + 3 + next(13), 5 + next(31))`. C++ leaves the
  order in which a call's arguments are worked out open; MSVC and GCC drew the length first, Apple Clang the start, so
  every such credit pressed other directions for other times on the Mac. Each is now drawn in a statement of its own, in
  MSVC's and GCC's order: the PC's credits are as before (the first run after the change gave the counts recorded above
  for them: 12 power changes and 23 drops in blk-gadgets, two icons in 796 frames of six in pink-gadgets). With the two
  lines swapped to Clang's order, this PC played the Mac's credits: pink-ach-six's boss
  came at 11251 and its core at 11254, the frames the Mac's run reported.
- **Nothing a player meets.** In play the board is given the keyboard's and pads' state, frame by frame
  (`Input::apply`), and in a replay its recorded presses (`ReplayPlayer`); neither goes through code like that. Looked
  for and not found in what feeds the board: another call or expression drawing twice from a generator, unordered
  containers (the program's only ones hold glyphs and log lines), the window's size or scale (the self-test draws at
  1920 x 1080 whatever the screen; nothing of the picture reaches the board), frames per turn of the loop (the self-test
  runs one a turn or a set number fast-forwarded; only `pace-by-clock` goes by the clock, for ten seconds, and the
  presses go by the board's frame everywhere), the clock and the EEPROM (fixed and fresh).
- **A thread's timing, in two groups' scripts.** `blk` and `pink` pressed Play while the board still booted behind the
  menus, which goes a frame a turn of the loop while the cards' art is cut on a thread: their credit's coin came at 1572
  here and 1500 on the Mac. They now wait, as every other group does, for the board to stand where it waits for Play
  (`before_play` in `selftest_blk.cpp` and `selftest_pink.cpp`), so the coin is at 1572 on both. Where those credits
  end still differs by some frames (the script leaves them after a state and a screenshot written on threads); their
  presses are the same up to the shorter's end.
- **Replays compared.** The self-test writes each credit's replay beside its pictures, `replay-<group>-<n>.toml`
  (`App::selftest_keep_replay`; presses and the EEPROM the board began with, nothing of the ROM set), so the two
  machines' can be held side by side. The same tree on this PC and on the Mac: blk-gadgets' two, pink-gadgets' two and
  pink-ach-six's are the same file but for the time it was recorded, the work RAM and picture CRCs each machine's own
  board ended on among them; blk's and pink's four have the same presses up to the shorter's end. A replay is presses
  by frame from power-on, so one recorded on either system plays on the other to the same end.
- **The three rules, as the game does it.**
  - *Shot power (blk-gadgets).* The Mac's frame 6891, level 0 and 0 of 1 to level 1 and 1, is two power items taken in
    one frame. Each item that left the air in the frame now counts, taken one after another: a power item adds one, or
    makes the next level when the game's own table (the bytes at 0x0C189BEC, read from work RAM) says the level is full;
    a level item makes the next level; both kinds at once may come in either order. Scripted so it is tried on every
    system: in the first credit, the first power item in the air from 600 frames after the coin is copied into a free
    item slot (its 0x60 bytes, `Machine::poke_work_ram`) and the ship is sent to the two. The game takes both in one
    frame (frame 2695 here: level 0 and 0 to level 1 and 1). Tried first on the runner: a copy of slot 0 into slot 5
    before frame 2600 of blk-long-play was taken with it at 2663 (0+0 to 1+1); in that frame the original's flags go to
    0xC0000000 and the copy's slot to 0.
  - *The boss's coming (pink-ach-six).* The tracker takes stage 1's boss as come once any part of it (an enemy of its
    core's kind, the death handler they share) is in the fight inside the field (`watch_boss`); the test's own reading
    waited for the core itself. The parts lead the core in by 3 frames (11251 and 11254 on the Mac, 11372 and 11375
    here), and the Mac's ship was hit between them, at 11253: rightly no `boss_no_miss`. The test now reads it by the
    tracker's rule from the slots itself (`Eyes::look`), and, as the tracker does, a hit in the frame the boss comes
    counts as before it. Scripted: in the frame after the boss comes, while its core is still on its way, the ship is
    set hit as the game's hit sets it (state 0xE0, bit 0x10 of the block's byte +0x0F, the byte +0x28E to 0); the game
    plays the loss from there. The step also wants no other hit from the core's coming to the boss's end (none came,
    to the end at 11828, on the PC and the Mac): by the core-only rule that fight had no miss and `boss_no_miss` was
    due, so only the rule of the boss's coming withholds it. Tried first on the runner in pink-long-play: set at 2300,
    the ship was hit for 180 frames, came back (0xA0) for 60 and was in play at 2540 with one ship fewer, as after its
    own hit at 2473.
  - *The ship icons (pink-gadgets).* 453 frames here and 874 on the Mac had fewer icons than ships, "something drawn
    over them". Looked at, nothing was. (a) After the test sets the stock in memory, the game's display keeps the count
    it had until its own code next changes the stock (5 set at 2270, 2 drawn until the loss at 2780): 449 of the 453
    frames here. (b) In the two frames after a continue the board holds the player in play with two ships while the
    picture still shows the continue's countdown over the stock; the test counted frames as steady across the time out
    of play. Now steady frames start again after any frame out of play; while a stock the test set stands the icons
    must be the count before it (908 of 908 frames here), and otherwise exactly as many as ships, every frame looked at:
    6311 of 6311 here, and 6244 of 6244 and 1445 of 1445 on the Mac's credit (played here in Clang's order).
- **What ran where.** This PC, on the final code: `ibara smoke --only blk-gadgets pink-gadgets pink-ach-six blk-ach
  pink-ach` (with the groups they need, 23 steps), all passed. The Mac (`ibara mac smoke --only blk-gadgets pink-gadgets
  pink-ach-six`, with `base`, `blk` and `pink`): all passed with the press order fixed and the new boss and power rules,
  the replays above compared from it; the icons' rule as it ended (no enemy reach, steady frames restarted out of play)
  ran on its credits here only, in both orders. A first whole `ibara mac smoke`: `log-crash`, `log`, `base`,
  `release`, `engine-same`, `screen-picker`, `ach-p2`, `blk`, `pink`, `packaging` and `first-starts` passed in their
  usual times, then every group after them (Ibara's `gadgets` and `select` as well, which run none of this task's code)
  hit the 900 s limit together, and a later `base` alone (7 s before) hit it too. Then the program was made to keep no
  window state (next point), and the whole `ibara mac smoke` passed: 140 steps, 38 groups, none longer than 246 s
  (`first-starts`). Its pink-ach-six credit gave the PC's frames (came 11372, hit 11373, core 11375, beaten 11828, no
  hit between the core's coming and the end) and the same replay file as the PC's; `pink`'s two press the same as the
  PC's and end 10 and 11 frames sooner.
- **Windows restored after a start that ended badly.** macOS restores a program's windows at its next start after one
  that crashed or was killed, and first asks whether to in a dialog the start waits on. `log-crash` crashes three
  starts on purpose, the self-test kills a group's start at its limit, and a player's game can crash too: the next
  start waited behind a question about windows the program never keeps. `main` now sets, in the program's own
  preferences before SDL opens anything (CoreFoundation's `CFPreferencesSetAppValue`), `ApplePersistenceIgnoreState`
  to yes and `NSQuitAlwaysKeepsWindows` to no. The dialog itself was not seen (no one was at the Mac): the hang above
  fits it, and with the setting the whole run passed. It does not touch the board.
- **`pace-by-clock` under load.** In the gate on this PC, all groups side by side, the board ran 601 frames in 10.001 s
  but the speed gadget read 60.53 at the end, over the step's 60.5: its pace is the last two seconds', and after a
  stall the board makes the frames up. The step now reads the gadget every turn of the loop over the last eight
  seconds and wants the middle reading within 59.5 to 60.5 (59.95 of 25,723 readings, 59.85 to 60.30, alone here). Its
  frame count is as before; one run here while the PC was busy got 76 turns of the loop a second and 517 frames, and
  failed on that, as it should.

## The museum (the `museum-engine` task, 2026-12-23)

`app/src/museum.*` (the engine), `app/src/museum_recipes.cpp` (the places and sizes), groups `museum` (Ibara),
`museum-blk`, `museum-pink`. Nothing is drawn yet; the catalogue is made from the player's set on a worker thread
(`MuseumJob`) and kept as `{data}/<game>/cache/museum-<version>.bin` (magic `RGMUS1`, keyed by the set's CRCs and the
recipe's version). A cache that cannot be read whole (cut short by a full disk or a crash, or of another set) is read
into a catalogue of its own and thrown away: the job's catalogue stays empty and is made afresh, never doubled. The
repository holds phrase numbers, frames of a run and rectangles of video RAM only.

**Sounds: how they were found.**
- Every phrase of the chip's table (`u23`+`u24`, 4 bytes a phrase at 0: bits 4-6 of the first byte the parameter
  table, the other three the offset in bytes / 8) is one entry, decoded by the machine's own `mpeg_audio` as
  `Ymz770::sound_stream_update` does (blocks until one fails, is empty, or is short). Phrases that point at the same
  data, or decode to the same samples, are one entry with the others in `also`. Lengths come from that decode; the
  catalogue plays them through a `Ymz770` of its own (`PhrasePlayer`), keyed as the game keys them.
- **Music or not** is told by the chip's sequence table (at 0x400, 4 bytes a sequence; register/data pairs, 0x0e a wait
  of `timer * 32 + 32` samples, 0x0f the end; 0x40+4c phrase, 0x41 volume, 0x42 pan, 0x43 key-on with bit 0 the loop):
  a phrase some sequence keys on is music. Every music sequence keys channel 0 with the loop bit and then waits exactly
  the phrase's length. In play the games start music only through sequencer 0 on channel 0, and key every other phrase
  on channels 1 to 7 themselves, without the loop bit (seen by watching the chip's state every frame: long credits of
  random play with continues through all six stages, 140,000 frames of Ibara, 120,000 of Black Label, 140,000 of Pink
  Sweets, beside the stage counters at 0x0C392B08, 0x0C3C4170 and 0x0C5C00CA).
- **Titles** are only what the game uses the piece for, from those credits: the stage counter when channel 0 was keyed,
  the game-over and score-table screens. A stage's music is an opening phrase played once (its sequence's end, then the
  next) and a body that loops: "Stage 1 (opening)", then "Stage 1". Ibara: stages 1-6 are phrases 15/16, 19/20, 21/22,
  17/18, 23/24, 25/26; the boss 9/10, the stage 6 boss 7/8, the last boss 33, after it 2, game over 6, the score table
  4/5. Black Label: the ship select 0; stages 27/28, 19/20, 21/22, 31/32, 29/30, 25/26; the rest as Ibara. Pink Sweets:
  the character select 10; stages 0/1, 2/3, 4/5, 21/22, 23/24, 18/19; bosses of stages 1-2 14/15 and of 3-5 16/17; stage
  clear 20; game over 8; score table 12/13. A body was "seen to loop" where it ran past its length; Ibara's and Black
  Label's 2 ran 2.3 s and the game moved on to its second loop. Music never heard in those credits keeps its number
  ("Music 11"): Ibara 0, 1, 3, 11, 12, 27-32; Black Label 3, 11, 12; Pink Sweets 6, 7, 9, 11, 25-30.
- **Effects and voices**: no table of them in the program ROM (the numbers are immediates in the code). GUESS: the split
  is by where the table keeps them and how they sound. In Ibara and Black Label phrases 57-125 are 0.2-2.2 s and
  unpitched (mean autocorrelation over 40 ms windows about 0.04), 128-193 are 1-4.6 s and pitched like speech (about
  0.35); Pink Sweets' 35-95 are short and unpitched, 96-255 2-7 s and pitched (0.3-0.8). So voices are from 128 (Ibara,
  Black Label) and from 96 (Pink Sweets); `MuseumRecipe::voices_from`.
- The chip is set as all three games set it: register 0x01 (main volume) 64, register 0x02 0x30 (no boost, clip
  limiter 3), unmuted. Channel volumes are the commonest the games gave: music 70 (Ibara), 110 (Black Label), 45 (Pink
  Sweets); effects 28, 20, 16; voices 56, 56, 35. The pan is the middle (0x08 → 64).
- **Coverage**: every phrase with something in it. Ibara 167 entries (32 music, 69 effects, 66 voices); Black Label
  166 (31, 69, 66); Pink Sweets 254 (31, 63, 160). Phrases 34-56, 126-127 and 194-255 of Ibara and Black Label all
  point at one empty entry (atbl 2), and are left out.

**Pictures: how they were found.**
- The blitter's operation list for the frame lies in work RAM at the blitter's own list address (read from its saved
  state); its draws (`0x1xxx`, ten words) copy a rectangle of video RAM onto the screen, the screen's top-left in video
  RAM being the clip shadow registers (Ibara and Black Label alternate 416,136 and 32,136; Pink Sweets 32,128 and
  416,128). A picture is the plain draws (no blending; tints applied as the blitter applies them) whose source lies in
  the recipe's rectangles, on the screen at all, each drawn whole in the list's order, upright, cropped. Draws that
  blend all but opaquely (source mode 0, destination mode 4, both alphas 0x1c or more: Ibara's sea, the ship select's
  portraits) count as copies at the source alpha. Where several things are drawn from the same art, the draws that
  touch one another nearest a point of the screen are one thing; an animation follows it frame to frame and keeps its
  first draw still.
- The run is one credit from power-on (the menus' clock, a fresh EEPROM) with the museum's own presses
  (`MuseumPresses`, seed 1). The rectangles and frames were found by listing the draw list at frames of that run (a
  research tool under `local/`), grouping touching draws by the 256 x 256 block of video RAM they come from, and looking
  at each group's picture. The art for a stage is uploaded to the same place every run, the run being the same.
- **Coverage**: Ibara 10 (the stage 1 boss with its wings, the player's ship, the ship select's pilot, stage 1's
  ground, a spinning blade animated over 4 frames, a gold pod, a harbour turret, a tank; stage 2's ground and its great
  tank); Black Label 10 (the stage 1 boss with its wings' pods, the select's pilot and ship, the player's ship, stage
  1's ground, a fortress, a hovercraft, a spinning blade animated; stage 2's ground and its great tank); Pink Sweets 9
  (the select's faces and a select figure, the heroines' cut-in, the player animated, a round robot, a large flyer,
  stage 1's ground, the stage 1 boss; stage 2's sea and rocks). The run is one credit of 14,600 frames (Ibara), 13,600
  (Black Label) and 12,600 (Pink Sweets): through stage 1's boss (in the fight from 6870, 7183 and 9117) into stage 2
  (from 11973, 10848 and 11932), about 40 s each. Not covered: stage 2's boss and stages 3-6, their bosses and the
  endings. The credit plays every stage in real time (Ibara's stage 2 boss had not come by frame 18,500), so stage 3
  would be some 40,000 frames in; and no way of starting a later stage was found: writing the stage counters (Ibara
  0x0C392B08 to 4 at 1870 or 1885, Pink Sweets' 0x0C5C00CA to 1 at 2059) or the candidates beside them (Ibara
  0x0C38C54C, 0x0C38C91D; Black Label 0x0C3C4162) before the stage loads does not change the stage loaded. A later
  task that finds the stage's index (or uses saved states made on the player's PC) can add them to the recipes.
- A thing is taken where it stands wholly inside the screen: Black Label's boss at 7220 (at 7400 it sways out at the
  right, and its outer left wing was missing from the picture), Pink Sweets' large flyer at 6780. Pink Sweets' boss
  reaches above the screen through its fight; its draws are each drawn whole, so the picture shows its crown whole.
  The boss's wing pods (Black Label, video RAM 2816,2304 and 2048,2560) are drawn only until they are shot off.
- Pink Sweets' stage 2 sea is drawn into video RAM beside the screen (draws with the clip register's screen bit off),
  then copied to the screen a line at a time (from 864,136-456, 324 or 328 wide), each line shifted for the waves; the
  picture takes those lines and the rocks drawn over them.
- Left out: the floating mines of Ibara and Black Label (at that frame less than a fifth of what their draws wrote
  was still on the screen: later draws cover them), and Black Label's tanks at 4000 (the group nearest was a shadow).
- GUESS: Pink Sweets' ground differs from the screen the game drew in about 0.2% of the pixels its draws were last to
  write (at frame 2600; 2.6% at 4001; its stage 2 sea at 12500 in 24 of 65,183), at the edges of scrolling scenery.
  The cause is not established; the game may rebuild the start of its list in place before the frame ends. Ibara's
  and Black Label's pictures, and Pink Sweets' sprites, match the screen exactly.

**The self-test** (`museum`, `museum-blk`, `museum-pink`, a game a group, about 45 s each here): every recipe entry
made, none blank, none cut off (no plain draw of nearby art drawn among a picture's own and over it is left out: it
caught the Ibara boss's wings and wing tips and Black Label's wing pods; and none of its own art drawn wholly off the
screen touching it: it caught Pink Sweets' large flyer at 6600), none twice, the cache read back the same and, cut
short at each tenth, refused without a thing read into the catalogue; and ten or more of each game against the game in the
same run: each picture against the screen as the list drew it (the list replayed for which draw wrote each pixel last),
three sounds against the speaker by normalised correlation (0.83-0.99: the game's effects sound over them). Pictures:
`museum-<game>.png`, one sheet a game.
## Practice (the `practice-engine` task, 2026-12-23)

The engine (`app/src/practice.*`, nothing drawn) takes over a replay at a frame, or starts a credit at a stage or a
boss, in all three games. Every such credit is Casual from its first frame and its replay's head says
`practice = "stage 3"` (or `"boss 2"`, `"take over at frame N"`); it earns nothing (`earns()` in `replay.h`: no
achievement, no leaderboard, and the EEPROM's score table is not kept). The memory practice writes goes in the replay
as `pokes = "FRAME:ADDRESS:BYTES ..."`, written before that frame runs, so the replay plays back exactly
(`ReplayPlayer` applies them). Found with the runner (`--watch`, `--poke`, `--ram`, `--cputrace`) on this Mac; the
addresses in the program are the ones below.

- **How each game holds its stages.** A scene list per game: 6-byte entries (a time word, the command word 0xFF02
  "next scene", the scene's id). The stage counter goes up by one as each scene is entered; the scene byte says which.
  - Ibara: counter 0x0C392B08 (2 in the first stage), the list's place saved at 0x0C392D10, the depth of the script at
    0x0C28530C, the scene byte 0x0C22486E. The script runner (0x0C061550, command 2) reads the next entry from the saved
    place when the scene before it ends. The list's order of scenes: 1 3 4 2 5 6.
  - Black Label: the same form, counter 0x0C3C4170, place 0x0C3C4378, depth 0x0C2A6D90, scene 0x0C23E0A6; 1 3 4 2 5 6.
  - Pink Sweets: counter 0x0C5C00CA (0xFF for a frame as the credit is set up, then 0), the list read in place through
    the pointer at 0x0C4ABEDC (no saved place), scene 0x0C3B64A6; seven stages, 1 6 2 3 4 5 7.
- **Start at a stage N**: the credit is played from power-on by its own presses (coin at 1500, Start, the stick and the
  press for the ship) to the first stage's entry: Ibara and Black Label in the frame where the counter is 1 and the depth
  1, Pink Sweets in the frame where the counter is 0xFF and the entry under its pointer is 0xFF02. There the list's place
  (or pointer) is moved on by N-1 entries and the counter set to the stage before; the game's own code then enters
  stage N, loading its scene, banner, music and enemies. The board at that entry is kept (per game and ship), so the
  next start goes from there. Verified by `practice-stage-starts`, every stage of every game: the counter and scene
  byte are the stage's, the place is as the list says, and the first ten kinds of enemy in its first 520 frames are the
  same, in order, as in runs that reached the stage by play (Ibara's and Black Label's stage 4 bring two kinds in
  either order by a frame; the first ten agree).
- **The values a start may set**, written the frame after the stage began (and kept 150 frames on, checked):

  | Value | Ibara | Black Label | Pink Sweets |
  |---|---|---|---|
  | Lives (ships in stock), at most | player +0x253, 5 | +0x25A, 5 | +0x27B, 5 (six is endless, "Pink Sweets") |
  | Bombs | +0x256, 4 | +0x25D, 4 | none |
  | Bomb pieces | +0x257, 38 | +0x25E, 39 | none |
  | Shot power (and +1, its count to the next level, set to 0) | +0x254, 4 | +0x25B, 6 | +0x27D, 3, by its items (below) |
  | Options, by the game's items (below) | count +0x26A, 3; types +0x265.. (type*2) | count 0x0C29749B, 7 | count +0x290, 2 |
  | Medal chain step | 0x0C392D78, 18 | 0x0C3C53E0, 18 | none |
  | Shield charge | none | none | +0x286, 0x80 |
  | Rank (long word, lower is harder) | 0x0C27DFF8 | 0x0C297A3C | 0x0C453AB0 |
  | The ship | one for one player | weapon type +0x07 (0 or 4) | character +0x0B (0, 4, 8, 12) |
  | Custom type | none | A-D, the low two bits of +0x07 | none |

  Player blocks 0x0C283794, 0x0C29D1D8, 0x0C49C5DC (the gadgets' own; how each byte was found is in "Rank, medals, items
  and bombs" and "Gadgets for Black Label and Pink Sweets"). The rank is never set easier than the ceiling the game
  holds then (0x0C21F5E4, 0x0C237C0C, 0x0C3B0B08): a lost life puts it back up to the ceiling, never past. Verified in
  memory and on the game's own display: the start with other values differs from the plain one only in the HUD's bands
  (the stock, bombs, power, shield bar), nowhere in the play field. Pink Sweets draws its stock only when bit 31 of the
  long word at player +4 is set (the HUD's loop 0x0C075872 calls 0x0C0782F0, which clears it): practice sets it with
  the lives, else the old stock stays drawn.
  **Options and Pink Sweets' shot power are made by the game's own items.** An option is an object the pickup builds
  (Ibara 0x0C06BB60 into four slots at 0x0C27DC84; Black Label's from its own list; Pink Sweets 0x0C083220, object
  0xC4000004), so writing the count alone gives a count with nothing flying. Practice instead puts items in free slots
  of the game's item pool, each written field for field as the game's own drop writes it (Ibara: pool 0x0C38C064, 0x54
  bytes, 256 slots, spawn 0x0C06CC20/0x0C06B730/0x0C06ACA0, kinds table 0x0C177790; Black Label: pool 0x0C3BC7CC, 0x60
  bytes, 256 slots, spawn 0x0C07CD80/0x0C07CC00/0x0C07BF80, kinds 0x0C189B20; Pink Sweets: pool 0x0C5B68EC, 0x6C bytes,
  free slots from the word list at 0x0C5B026C to 0x0C4535E8, spawn 0x0C083CD0/0x0C082AB0, kinds 0x0C1087F4), placed on
  the ship; the game moves a new item once and takes it on the second frame (Pink Sweets' characters 2 and 3 enter the
  stage three frames earlier, before the pickup runs: there it takes three; practice runs on until the game has taken
  them all, at most 60 frames). Ibara's option item takes the type chosen (0-6, its drop codes 8-14; type 5 shows
  "MACHINE GUN"); Black Label's gives the next type in the game's own order (table 0x0C186870: 5 6 2 0 1 4 3, the first
  not held, 0x0C22E028 + 4*type), so its types are not a choice; Pink Sweets' power item (kind 0, 0x0C082C60) adds one
  level up to 3. Each pickup moves the rank as in play (Ibara 0x10000, Pink Sweets 0x4000 an item): the rank is
  written after them. Verified with `--watch` on the counts and slots, on the pictures (the options flying, Black
  Label's HUD foot naming the types taken) and by `practice-stage-starts`, which asks the count, the types (Ibara) or
  Black Label's held types and the power the frame after and 150 frames on.
  **Black Label's custom type** (A-D) is chosen at its second select by the stick held down before the press (the
  start presses it from coin+220, every 12 frames); it is the low two bits of +0x07 (weapon*4 + custom), checked at
  every stage start.
  Left out, with the reason: Pink Sweets' bombs, pieces and medal chain (the game has none), Pink Sweets' speed (the
  player's own choice in play), Black Label's option types (the game hands them out in its own order) and Pink Sweets'
  (one kind). Ibara's ship for one player is Bond; player 2's Dyke is not offered.
- **Start at a boss**: no way of the games' own to a boss was found (the scene list names stages, not bosses), so
  the stage is run on from its start in memory, nothing pressed, the ship kept from harm by the game's own time without
  harm: the byte at player +0x269 (Ibara), +0x288 (Black Label), +0x28F (Pink Sweets) is set to 236-240 as a ship comes
  back and counts down to 0 (watched with `--watch` over lost lives; in Ibara the same byte counts a hit's frames to the
  life's loss, under the hit state 0xE0). While the ship is in play (state 0xDC, Pink Sweets 0xCE) and it is under 16,
  practice sets it to 240 again (30-42 times a stage; each write is in the replay). The boss is the frame `boss_here`
  (a core worth 100,000 or more, "Bosses") first sees it; the board goes back to the last of the states kept every 300
  frames and runs on to two frames before the frame before (the items' two frames), the items are put, then the values
  set. The guard is then set to 120 and left to the game to count down, as it does for a ship coming back: with the
  guard put to 0 at once, Black Label's ship was destroyed by the bullets already on the board in the boss's first
  frames. `practice-boss` checks the ship in play and its lives kept through those 120 frames, and the guard at 0 at
  their end. Measured (cache timing, this Mac's Apple Clang build, the interpreter): Ibara stage 2's boss at frame
  8554, 23.8 s; Black Label's stage 2 at 8784, 22.3 s; Pink Sweets' stage 1 at 11461, 36.9 s; hits taken 0 in each.
  The state is kept (`PracticeKeep`) for the next try: 0.12-0.15 s of the thread's CPU. Pink Sweets' stage 2 boss
  comes 17,852 frames after its start, too long for the self-test.
- **Take over and Start again**: the replay is played to the frame, its pokes before it kept, and the credit goes on
  from there with everything as it was. Start again loads the state saved at the start with `Machine::load_own_state`
  (no copy of the board for rolling back, the program's CRC computed once): 15-55 ms wall, at most 49 ms of the
  thread's CPU while two other groups ran (`practice-take-over` asks under 0.1 s).
- **The rank to offer**: `replay_rank_moments` plays a replay (not a practice one) and reads the rank as each stage
  begins (the counter moving on from the stage before) and as its boss comes. They are kept in
  `{data}/<game>/practice-ranks.txt`, one line per replay file: `name 1:s:CFEB58 1:b:DFCEB0 ...` (stage, s or b, the raw
  rank); a replay is read once, a deleted one dropped. The offer: lowest (the highest raw value), usual (the median) and
  highest (the lowest raw). With no replay of that stage, a fixed table (`practice.cpp`, `kTable`) made by one scripted
  credit per game: factory-fresh EEPROM, the self-test's clock, cache timing, coin at 1500 and Start, then the shot held
  50 frames of every 60 with the stick moved at random (seed 7), its lives set to 2 every 300 frames from frame 2000 so
  it goes through every stage; the rank read with `--watch` at the counter's moves and at the boss's coming by the
  same rule. Such a player is hit often and each hit puts the rank back to its ceiling: the table is an easy credit's
  (Black Label's mostly 0xFFFFFF, the ceiling there). Stage starts and bosses in that run (frames): Ibara 1881/6841,
  11043/17769, 24054/32977, 41616/53169, 68012/83241, 87681/99417; Black Label 2111/7049, 10381/17081, 22897/31369,
  36364/47881, 56656/70233, 74390/86193; Pink Sweets 2059/8481, 12242/25761, 34562/48977, 59702/78393, 91622/103153,
  119884/165753, 190160/209361.
- **The self-test**: `practice` (about 85 s alone here): per game a take-over at frame 3000 checked frame by frame
  against the same inputs played straight to 4500, and Start again; every stage's start (two threads a game), the
  rank compared with the one chosen (or the game's ceiling, if easier) less at most 0x700 a frame, the shield with the
  one chosen plus at most one charge a frame, the score 0, the options, power and custom type as chosen; every
  replay played back from power-on to the same picture and RAM; the Casual mark and practice head; the rank file made
  from the straight and take-over replays, read again without replaying, a deleted replay dropped.
  `practice-boss` (about 85 s): one boss a game with every option and the power at its most, its 120 frames without
  harm watched, its second try from the kept state, and its replay played back.
  Pictures: `practice-take-over.png`, `practice-stage-starts.png`, `practice-boss.png`.
- **The runner**: `Machine::load_own_state` (a state this machine saved; no rollback copy) and the program's CRC
  cached after the first computation; states and their checks are otherwise the same. On this Mac `ibara check` fails
  the same way with these files and with the runner as it was before the task: `m1` and `m2` at frame 33, `blk` at
  43 and `pink` at 41 (the clock's copy at boot), the same CRCs either way; `m0`, `m4` and the pace cases pass.
## A faster blitter (the `fast-blitter` task, 2026-12-23)

The blitter (`runner/cv1k_blitter.*`) draws with a fast path, four pens at a time (`cv1k_blit_simd.h`: SSE2 on
x86-64, its baseline only, no check of the processor at run time; NEON on arm64; elsewhere the plain loop), and keeps
MAME's loop, a pen at a time through the colour tables, as the plain path and the reference (`Cv1kBlitter::draw_sprite`
takes either). Nothing it computes moved: video RAM, picture, busy time, save states and traces are the old ones bit
for bit (below). Worker's PC, Windows 11, MSVC release, **not quiet**: the owner was using it, and
the same build's figures moved by up to 30% from run to run, so the ratios measured inside one run are the figures to
read.

- **Where the time went** (`ibara-blit kinds --hot`, a new developer tool, `runner/blit_tool.cpp`: each long play's
  18,000 frames, cache timing, on the recompiler, every part of the blitter's work timed with the time stamp counter
  through a watcher, `Cv1kBlitter::Watcher`, null in play; the old code): the blitter was 33.2, 34.6 and 37.8% of the
  frame (Ibara, Black Label, Pink Sweets), of which draws 29.1, 30.5 and 33.4, the screen copy 1.7-1.9, the list's
  delay walk 0.8-0.9, uploads 0.3-0.4. By what the draws do (% of the frame; time stamp ticks a pixel in play / with
  the draw's memory in the cache):

  | Game | Plain copy | Blended | Tinted, unblended | Tinted and blended |
  | --- | --- | --- | --- | --- |
  | Ibara | 9.2 (2.40 / 1.97) | 7.4 (7.98 / 7.27) | 6.7 (3.97 / 3.59) | 5.8 (7.83 / 7.48) |
  | Black Label | 8.4 (2.41 / 1.94) | 7.9 (8.17 / 7.45) | 7.5 (4.40 / 3.93) | 6.8 (7.47 / 7.04) |
  | Pink Sweets | 14.1 (2.39 / 2.32) | 7.7 (6.35 / 5.51) | 4.8 (6.06 / 5.46) | 6.8 (6.45 / 5.92) |

  Transparency is nearly everything (opaque draws are Pink Sweets' copies and the small tinted sprites); flip is under
  2.5% of the draw time. The blend modes met are source mode 0 with destination modes 0,
  1, 4 and 7 (4 the commonest in Ibara), and a little of 1/7 (Black Label) and 2/0 (Pink Sweets). Sizes: in Ibara 44% of the
  draw time is rows 32-63 pens wide (sprites), 16% single rows 256-511 wide, 11% columns 4-7 wide and about 200 rows
  tall; Pink Sweets has many tall columns 2-7 wide and whole-screen layers. **Waiting on memory** is small: run again
  with its destination put back and its memory in the cache, a draw takes about 89% (Ibara), 88.5% (Black Label) and
  93% (Pink Sweets) of its time in play, so 7-11.5% is waiting (this understates it for tall draws, whose pages leave the
  TLB in between: each row is 32 KB from the last, so every row is another 4 KB page and every row of a sprite falls in
  the same set of the L1 cache). The draws were arithmetic: a pen at a time through three table lookups per channel.
- **What was done.**
  - *Four pens at a time.* Two pens' channels make eight 16-bit lanes; the tables become formulas: colrtable[x][y] =
    min(x*y/31, 31), colrtable_rev[x][y] = the same with 31-x, colrtable_add[x][y] = min(x+y, 31), the division
    rounded down as (x*y*2115) >> 16, exact for every product up to 31*63 (2115 is the only multiplier from 2100 to 2139
    that is; 2116 is wrong for six products above 961, which the clamp hides, 2114 for 123, 76 of them after the
    clamp). In a blend every operand
    is 0-31, so no product there needs the clamp; only the tint's (0-63) does. One template, `draw_rows<Fast, ...>`,
    holds MAME's clipping and row loop for both paths (520 functions each, as MAME's tables); a row is drawn four pens
    at a time, then two, then one, a transparent pen's destination read and written back as it was.
  - *Rows over their own source* (Pink Sweets draws some in place: 124,000 rows in its long play): four at a time
    gives the plain loop's result when source and destination do not overlap, or (no flip) the destination starts at
    or before the source or four or more pens after it; any other row takes the plain loop. Tested once a draw where
    the source rows cannot reach the destination's span of video RAM, else for each row.
  - *Four transparent pens* are not worked out (blends and tints); a transparent copy 64 pens wide or more skips four
    transparent pens and writes four opaque ones without reading the destination.
  - *Narrow copies take the plain loop*: rows of a copy under 8 pens wide (the tall columns) were twice as slow four
    at a time (`ibara-blit bench`, frames 6001-6600 of Pink Sweets: opaque copies 4-7 wide 8.3 ticks a pen against
    the plain loop's 3.8); a pen at a time they match it.
  - *The screen copy* is two block copies a row instead of a masked index a pen (1.7-1.9% of the frame to about
    0.4-0.5% in Ibara's A/B run, where both paths have it).
  - Tried and dropped: prefetching the source and destination 8 rows ahead (no gain on the tall columns, within
    the bench's noise); four transparent / four opaque shortcuts on every transparent copy (slower on Ibara's
    32-63 wide sprites, whose edges mispredict: its transparent copies took 1.38 ticks a pen with them in one A/B
    run, 0.96 in the final code, 2.40 a pen at a time).
- **The proof** (`ibara-blit prove`, no ROM set): for each of the 520 kinds, every source alpha and destination alpha
  the kind reads (32 each; one value of one it does not), every tint value 0-63 (the three channels' different), rows
  31 or 255 pens wide holding in each channel every (source, destination) pair, and for destination mode 2 (which
  adds the source's red to every channel) every (source red, destination red, destination value) triple, opaque bit
  both ways: 1.92 G pens drawn both ways, alike. Every pen the video RAM holds has channels 0-31 and only the opaque
  bit above them (uploads and draws write no other), and those are all the inputs a channel's result depends on in
  the plain code, so this is exhaustive for the arithmetic. Then 200,000 random draws of random kinds on two copies of
  a random video RAM: sizes of 1 to 1,200 by 64, clip windows across the video RAM's edges and far past its sides
  (rows that run into other rows), a quarter of them over their own source a few pens either way, both flips: alike
  (199,307 rows over their own source). 293 s; `--quick` (every 5th alpha and tint, 20,000 draws) 6 s. Faults put in
  on purpose and taken out: rows over their own source taken four at a time (found at the 69th random draw), the
  multiplier 2114 (480 of the 520 kinds differ); 2116 passes, rightly. **The NEON half** (arm64), built with Apple
  Clang on the owner's Mac (Apple Silicon) and proven there by the same full proof (`uv run ibara mac prove --blit`:
  `runner/recomp/prove.py --blit` runs `ibara-blit prove`): "fast path: NEON", the same 1.92 G pens and 200,000
  random draws, alike, 284 s. So it is on by default on arm64 as SSE2 is on x86-64; `-DIBARA_BLIT_SIMD=OFF`
  (`runner/CMakeLists.txt`, defining `IBARA_BLIT_NO_SIMD`) builds the plain loop alone anywhere, and then
  `ibara-blit prove` says "fast path: none" and that nothing is proven.
- **Bit for bit**: `ibara-headless --blit plain|fast` (fast by default) on the three long plays, cache timing, both
  engines, two turns: 12 of 12 pairs with the same trace (work RAM and picture CRC every frame) and the same save state
  at frame 9000, byte for byte. `uv run ibara check` 19 of 19; `runner/recomp/prove.py` 20 of 20.
- **The blitter's share** (`ibara-recomp-check --speed --profile`, the same measurement as "The games on the
  recompiler": the machine compiled with debug symbols for these runs only, % of the recompiler play thread's time,
  cache timing). The profiler now also names `draw_rows`, `fast::` and `calculate_vram_accesses` as the blitter; the
  last was "other" before, so its share then (0.24, 0.31, 0.31%) is added to the before figures. The new screen copy
  is two `std::copy` calls a row, which the compiler makes calls of the C library's memmove, and the profile files
  those samples under "C library and system", not under the blitter (the profiler sees the sampled instruction's
  function only, not its caller), while "before" counted the old copy, a loop inside `render`, as the blitter. So
  "after" here adds the screen copy's share as `ibara-blit kinds --ab` measured it in each long play (below: 0.55,
  0.46, 0.49% of the frame):

  | Game | Before | After (profile) | Screen copy | After | Half of before | Met |
  | --- | ---: | ---: | ---: | ---: | ---: | --- |
  | Ibara | 32.2 | 16.0 | 0.55 | 16.6 | 16.1 | **no**, by 0.5 point |
  | Black Label | 33.2 | 15.7 | 0.46 | 16.2 | 16.6 | yes, by 0.4 point |
  | Pink Sweets | 37.5 | 21.5 | 0.49 | 22.0 | 18.7 | **no** |

  **The target is met for Black Label alone**, and that narrowly: Ibara misses it by about half a point, Pink Sweets
  by 3.3 points. Ibara's and Black Label's margins are both inside the noise of one sampling profile on a busy PC.
  A second A/B run (`ibara-blit kinds --ab`, the three long plays, cache timing, recompiler, the frames taking the old
  code in full, old screen copy included, and the new in turn; the same build, the PC busier) gave the blitter 19.2
  against 33.9% of the frame in Ibara (0.57 of before), 19.3 against 35.0 in Black Label (0.55), 22.3 against 38.6 in
  Pink Sweets (0.58): by that run none of the three meets it. The watcher times each of its 8-9 million draws, which
  weighs more on the fast path's shorter draws than on the plain path's, so this run overstates the after share; the
  profile's figure is the one comparable with "before".

  On the interpreter (the same runs) the blitter went from 14.6, 15.5 and 18.6% to 6.2, 6.6 and 9.5%. Draws alone
  (`ibara-blit kinds --ab`, the frames taking the two paths in turn in one run): 2.80x faster in Ibara (0.708 against
  1.980 M ticks a frame; the blitter as a whole 2.43x, 16.3 against 32.2% of the frame, an earlier run whose plain
  frames had the new screen copy), 2.36-2.44x in Pink Sweets
  (blitter 21.0-22.2% against 36.8-36.9%). By what they do (Ibara): plain copies 2.54x, tinted 2.69x, tinted and blended 2.74x,
  blended 3.46x; by kind 1.7-4.6x, the least the flipped ones (1.7-3.2x) and the widest gains in rows 256-511
  (4.1x).
- **What stands in Pink Sweets' way**: its copies. Plain copies are 54% of its draw pixels (Ibara 42%) and they wait
  on memory, not arithmetic: four at a time they gain 2.3-3.8x in rows 16 pens wide or more (`ibara-blit bench`,
  frames 6001-6600) and nothing in the tall columns 2-7 pens wide (a row in another page and the same L1 set each
  time: 2-3 wide, 10-18 ticks a pen on both paths; 4-7 wide, 2.9-4.3, both now the plain loop; 5.5-8.3 four at a
  time). With
  its draws at ~2.4x, the blitter ends at 22.0%, not 18.7. Ibara misses by less (16.6 against 16.1) for the same
  reason in smaller measure: its plain copies (42% of its draw pixels) gain 2.54x, the least of its draws, and the
  delay walk and uploads (1.3% of the frame) were not made faster. Large pages (2 MB, which Windows gives only with the "lock
  pages in memory" right) or a tiled video RAM (which every reader of `vram()`, the states and the screen copy would
  have to follow) would be the next step; neither was done. The cache model's misses (10-12% of the frame) are now
  below the blitter in all three games, so they were left as they are.
- **Frames a second**, the machine alone (`ibara-headless --speed-out`, run_frame only), each long play's 18,000 frames,
  cache timing, one run at a time, two turns with the order swapped, "before" = `--blit plain` (MAME's loop: the old
  draws, with the new screen copy), "after" = the fast path; longest frame in ms (frame) after boot (601 on) and of all.
  The PC was busy: two pairs came out the wrong way round (Black Label interpreter turn 1, Pink Sweets interpreter turn
  2) and Black Label's 137 ms frame in one plain run is most likely the PC's (the other turn's
  longest is 15.5 ms).

  | Game | Engine | Before fps | After fps | Ratio | Longest after boot, before | after | Longest of all, before | after |
  | --- | --- | --- | --- | --- | --- | --- | --- | --- |
  | Ibara | interpreter | 228 / 263 | 281 / 312 | 1.23 / 1.18 | 14.9 (3732) / 14.9 (3784) | 14.1 (3760) / 13.9 (3760) | 95.0 (557) / 15.0 (54) | 14.1 (3760) / 19.2 (68) |
  | Ibara | recompiler | 710 / 580 | 888 / 887 | 1.25 / 1.53 | 8.7 (1507) / 8.9 (1507) | 8.6 (1507) / 9.3 (1507) | 18.9 (96) / 12.6 (96) | 11.7 (96) / 12.6 (96) |
  | Black Label | interpreter | 284 / 309 | 269 / 342 | 0.94 / 1.11 | 40.1 (12082) / 11.5 (610) | 14.8 (610) / 11.6 (610) | 40.1 (12082) / 11.5 (610) | 14.8 (610) / 11.6 (62) |
  | Black Label | recompiler | 520 / 552 | 783 / 861 | 1.51 / 1.56 | 136.8 (6477) / 9.8 (1507) | 13.5 (1507) / 27.1 (17987) | 136.8 (6477) / 15.5 (111) | 15.3 (111) / 27.1 (17987) |
  | Pink Sweets | interpreter | 292 / 328 | 370 / 298 | 1.27 / 0.91 | 16.2 (989) / 22.2 (12648) | 17.4 (16656) / 17.1 (982) | 16.2 (989) / 22.2 (12648) | 17.4 (16656) / 17.1 (982) |
  | Pink Sweets | recompiler | 602 / 678 | 771 / 954 | 1.28 / 1.41 | 13.7 (7237) / 7.7 (15708) | 12.8 (7237) / 6.4 (7237) | 22.6 (98) / 21.2 (98) | 21.0 (98) / 21.0 (98) |

  The recompiler gains 1.25-1.56x on the whole machine, the interpreter (in the cache timing, where the CPU is 80% of
  its frame) about 1.1-1.25x. **Not done as asked**: the goal wants these on a quiet machine; this PC is a person's
  and was in use throughout, so the table is a busy machine's, its fps ratios good to perhaps 30% and its longest
  frames (137 ms, 95 ms, 27 ms) not attributable to the machine. This table's "before" was `--blit plain` with the
  new screen copy (the old one cost a further 1.6-1.9% of the recompiler's time, profile above, `render`).

  **The measurement kept, for the owner to re-take on a quiet machine**: `uv run python runner/recomp/prove.py
  --blit-speed [--turns N]` (or `uv run ibara mac prove --blit-speed` on the Mac) runs each long play, cache timing,
  both engines, old against new one run at a time, the order swapped each turn, and prints frames a second, the
  longest frames, the load average before and after each run (where the system has one) and whether the two traces
  are the same. Its "old" is now the old code in full: `--blit plain` also copies the screen the old way, a masked
  index a pen. A second try here (the owner's PC busier still: single frames of 1.8 to 8.3 s, ratios 0.73-1.26x) and
  one on the Mac (its load average 2.3 at the start, up to 34 by the third run, other worktrees' checks arriving) gave
  no quiet table either; every pair's traces were the same, on x86-64 (SSE2) and on arm64 (NEON).
  - *On the Mac* (Apple Silicon, Apple Clang, NEON), the one stretch run with the load under 2, Ibara's long play on
    the interpreter: 320 frames a second old, 321 new (1.00x), the longest frame after boot 9.4 ms both. Frames
    1-3600 of the three long plays, one turn, as its load fell from 10 to 2.6: 1.00-1.06x on both engines (the
    recompiler 811-875 old, 821-925 new). So on Apple Silicon the whole machine gains little or nothing: its plain
    table loop is already fast there, and the four-at-a-time path is not a clear win on it. Measuring where its time
    goes there (`ibara-blit kinds --ab`) is the next step; the Mac commands do not run that tool yet.
- **The tool** (`ibara-blit`, built beside the runner): `prove [--quick]`; `kinds` (where the blitter's time goes in a
  scenario; `--hot` the memory waits, `--plain` the plain path, `--ab` both in turn); `bench` (a stretch of play's
  draws captured once and replayed on both paths from the same video RAM, by kind and width).
## Clips (the `clip-engine` task, 2026-12-23)

A clip is a stretch of a credit played again from its replay on a machine of its own, on a worker thread at low
priority, and written out as a video file (`app/src/clip.*`; the encoders behind `clip_codec.h`). Nothing is recorded
while playing. Written on a Mac (Apple Silicon); what could only be tried elsewhere is said where it comes.

### Choosing the encoder

The file must play in a browser, in Discord and on a phone. H.264 video with AAC sound in MP4 is the only pair every
one of them plays (iPhone's Photos and Safari included); VP8/VP9/AV1 with Opus in WebM plays in Chrome, Firefox,
Edge, Android and Discord's desktop and web clients, but on an iPhone only in recent Safari and not in the Photos app
(from the browsers' own compatibility tables as remembered, not tried on a phone here: GUESS). The candidates, each
against the task's terms (free to ship in a BSD-3-Clause program, no GPL/LGPL, no patent fee, small, built from
source on all three systems):

| candidate | licence | patents | verdict |
|---|---|---|---|
| x264, x265 | GPL-2.0 | H.264/HEVC pools | out: GPL |
| FFmpeg (libavcodec) | LGPL-2.1 (GPL with x264) | as its codecs | out: LGPL |
| LAME (MP3), shine | LGPL / GPL | MP3 patents expired | out: LGPL/GPL |
| OpenH264 (Cisco) | BSD-2-Clause | H.264 pool: Cisco pays only for *its own binaries*, downloaded at run time | out: built from source, a fee is owed |
| minih264e | CC0 | H.264 pool, no grant | out: patent fee |
| fdk-aac | Fraunhofer's own licence (not OSI/FSF free, no patent grant) | AAC pool | out |
| Kvazaar (HEVC) | BSD-3-Clause | HEVC pools; browsers barely play HEVC | out |
| libaom, SVT-AV1 | BSD-2-Clause | AOM royalty-free | possible, but large, slow to encode in real time without SIMD and big builds, and AV1 does not play on older phones |
| rav1e | BSD-2-Clause | AOM royalty-free | out: needs Rust |
| libtheora + libvorbis | BSD-3-Clause | royalty-free | out: Chrome dropped Theora, Safari never played it |
| libwebp (VP8 key frames) | BSD-3-Clause | royalty-free | out: intra-only, files far too big |
| **libvpx (VP8)** | **BSD-3-Clause** | **Google's royalty-free grant (`PATENTS`)** | **chosen where the system has no encoder**; its build is its own configure script and make (needs perl; nasm or yasm for x86 SIMD, else its plain C) |
| **libopus** | **BSD-3-Clause** | **royalty-free (Xiph, Microsoft, Broadcom IPR statements)** | **chosen**, its own CMake build everywhere |
| **Media Foundation** (Windows) | part of Windows | Microsoft's licence | **chosen on Windows**: H.264 Encoder MFT + AAC Encoder MFT |
| **VideoToolbox + AudioToolbox** (macOS) | part of macOS | Apple's licence | **chosen on the Mac**: H.264 + AAC-LC |

So: the system's own H.264 + AAC in MP4 on Windows and macOS (the program writes the MP4 itself, `clip_mp4.cpp`, so
the boxes, the timing and the edit lists are the same on both); on Linux VP8 + Opus in WebM (`clip_webm.cpp`, the
program's own WebM writer). libvpx is VP8 alone (`--disable-vp9`): VP9 is slower to encode for a smaller file (not
measured here), and VP8 already makes a clip at about the board's pace on one thread. A Mac program for one processor
alone has the free encoder too (the self-test then makes Ibara's clip with both); a universal Mac program does not
(libvpx's configure builds one architecture at a time). Windows has no free encoder: libvpx's build does not run under MSVC.

**Pins** (`app/clip_free.cmake`): libvpx 1.17.0 as the GitHub mirror's archive of the release's commit
6df3ec34557879fff673706f4a1d9fbd0f3a6f0e (SHA-256 073bd620...), libopus 1.5.2's release tarball (SHA-256
65c1d2f7...); their licences in `THIRD_PARTY.md` and, in the Linux release and a one-processor Mac release, in
`licences/libvpx.txt` (LICENSE then PATENTS) and `licences/libopus.txt`. The Linux build's container has perl and nasm
for it (`packaging/linux/Dockerfile`; without nasm it builds libvpx's plain C, `generic-gnu`). Opus's CMake prints
"ERRORRuntime cpu capability detection needed for MAY_HAVE_NEON" on an arm64 Mac: a message only, the build goes on.

### The picture and the sound

- **Size and edges**: the board's upright 240 x 320, every pixel a 3 x 3 block: 720 x 960, both a multiple of 16, so
  no encoder pads or crops. Turned to 4:2:0 BT.709 limited range by the program (`to_frame420`), each chroma sample the
  mean of the board pixels under it, and tagged BT.709 in the file (`colr` nclx 1/1/1 in MP4, `Colour` in WebM, and the
  encoders are told it too); ffprobe reads `bt709/bt709/bt709, tv`.
- **Rate**: 60.024 frames a second as the fraction 60024/1000: the MP4 video track's timescale is 60024 and each frame
  lasts 1000; WebM has millisecond timestamps and `DefaultDuration` 16,660,003 ns. How players round it, checked:
  AVFoundation's `nominalFrameRate` 60.024, ffprobe 8.1.2 `7503/125` (= 60.024 exactly) for both files, the self-test's
  WebM reader 60.024. Media Foundation's `MF_MT_FRAME_RATE` is read by the self-test on Windows (not tried here).
- **Bitrate**: 10 Mbit/s for the picture, 128 kbit/s for the sound: about 12.1 MB for ten seconds of H.264 (36-38 MB
  for thirty), 15.2 MB of VP8 (libvpx's real-time mode overshoots on this busy picture). Measured on Ibara's sea, the
  busiest stretch of the three games, as the mean difference from the board's picture (0-255 a channel) at seven
  frames: H.264 at 2.5 Mbit/s up to 11.8 (the sea smeared to mush, sprites' edges soft: seen on the sheets), at 6 up
  to 9, at 10 up to 7.1; VP8 at 10 up to 8.4. **Discord**: a free account uploads at most 10 MB (Discord's limit as of
  2024-25, not checked here today: GUESS), which a thirty-second clip at 10 Mbit/s exceeds; at 2.5 Mbit/s it would fit
  (3.2-3.4 MB for ten seconds) but looks poor. So a clip can be asked to fit in a size (`ClipRequest::max_bytes`;
  `clip::kShareBytes`, 10,000,000 bytes, is Discord's): the picture's rate is what fills 85% of it after the sound and
  64 KB for the boxes (`clip::video_bitrate_for`), at most 10 Mbit/s; under 1 Mbit/s the clip is refused at once ("The
  clip does not fit in N MB"); a file still over the size is made once more at the rate cut by as much and a tenth, and
  fails if it is still over. VP8 asked for less than the most may go to its coarsest quantizer (63, else 50), so it
  holds its rate. Measured (`clip-small`, Ibara's sea, ten seconds asked to fit in 3,333,333 bytes, a third of
  Discord's: 2.09 Mbit/s): Media Foundation 2,958,444 bytes, made once, the picture up to 15.5 from the board's (soft,
  every ship there); a thirty-second clip at Discord's size gets the same rate. Which size to ask for is the button's
  to decide.
- **Sound**: the board's 16 kHz mono through the game's own gain (the amplifier at 100%), three times up to 48 kHz by
  a windowed-sinc filter (145 taps, Kaiser beta 8, cutoff 8 kHz), the program's limiter (`limiter.h`) and to 16 bits;
  the filter's and the limiter's delays (72 + 96 samples) are taken off, so sample 0 is the instant the clip's first
  frame ends. Its length is the frames' to the nearest sample (`audio_samples_for`: 479,808.7 for 600 frames); the
  machine runs a few frames past the last for the tail.
- **Frame i** of a clip is the picture after board frame `first + i`, the frame the player saw.

### In step to a frame (AAC's priming)

Every AAC encoder puts silence before the first sample it is given (AudioToolbox 2112 samples, read from
`kAudioConverterPrimeInfo`; Media Foundation's is measured once, at the first clip, by encoding noise and finding it
again through Windows' AAC decoder). The MP4's audio edit list starts after it (`elst` media time 2112), the way
Apple's `afconvert` writes it. Measured with the Ibara clip:

- ffmpeg honours the edit list exactly (the raw stream with `-ignore_editlist` is 2112 samples late, with the edit list
  0).
- AVFoundation with only the edit list was 44 ms early: it skipped its own 2112 samples **and** the edit list's. With
  the edit list at 0 it skipped 2112 itself. What makes it read the edit list alone is what `afconvert` also writes: a
  sample group `roll` (`sgpd` version 1, one entry, roll distance -1; `sbgp` mapping every sample to it). With it,
  AVFoundation gives 479,809 samples, 0.00 ms from the board's at both ends; ffmpeg the same.
- Opus: `CodecDelay` and the OpusHead pre-skip say the encoder's look-ahead (312 samples at 48 kHz), and
  `DiscardPadding` on the last block cuts the sound to the frames' length.

The self-test finds where the clip's sound is against the board's by cross-correlation at its start and its end;
every clip is 0.00 ms (correlation 0.99).

### Files, progress, cancel, a full disk

- Written to `{data}/<game id>/clips/<game id>-YYYYMMDD-HHMMSS.mp4` (or `.webm`, `-2`... when the name is taken),
  through two hidden temporary files beside it (`.<name>.work`, the samples as they come; `.<name>.part`, the finished
  file), renamed into place at the end; both are removed on failure or cancel. Two clips at once get different names
  (chosen under a lock, the work file claimed at once): an early version gave the MP4 and the WebM of one moment the
  same work file and both broke.
- Before starting, the free space is checked against the clip's bitrate x length x 2.5 + 8 MB (the work file and the
  finished one side by side, and VP8's overshoot); short of it the clip fails at once with "The disk is full. The clip
  needs about N MB and M MB are free". A write failing with ENOSPC/EDQUOT/EFBIG (Windows: the same errno from the C
  runtime) gives the same message.
- Progress is the board frames run of those needed (catch-up included); cancel stops at the next frame.

### Play at full speed beside it

The worker thread lowers itself: Windows `THREAD_PRIORITY_LOWEST`, macOS QoS class utility (read back with
`qos_class_self`), Linux nice 15 for that thread alone (`setpriority` with its thread id, read back). Its encoders are
asked for one thread each where they take the asking (libvpx, Media Foundation's H.264 encoder; VideoToolbox decides
for itself): the encoders' own threads keep a normal priority, only the clip's is lowered. `clip-pace` plays a
board on the test's own thread, paced at 60.024 Hz, alone and then beside a clip at the program's low priority, one
board frame a tick and four (the work a computer four times slower does for one); this Mac, 10 cores, shared with
other work all along (loads of 20 to 75):

| | alone | beside a clip |
|---|---|---|
| 1 frame a tick: late ticks | 0-1 of 180 | 0 of 180 |
| 4 frames a tick: late ticks, board frames a second | 3-6 of 180, 238-239 of 240.1 | load 20: 169 of 537, 227; load 59: 1686 of 2971, 198; load 75: 1595 of 2361, 157 |
| CPU a board frame (4 a tick) | 1.7 ms | 3.4 (load 20) to 3.95 ms (load 75) |

So a computer four times slower than this Mac needs 41% of a frame's time for the board alone and 82-95% beside a
clip on this crowded machine. At the board's own pace nothing is late beside a clip; four frames a tick, the late
ticks grow with the PC's load, not with the clip: the board's CPU time a frame doubles because a Mac this busy moves
the thread to its efficiency cores.

The gate's Windows PC (16 cores, two Media Foundation threads then), running every group side by side: one frame a
tick, alone 21 of 176 ticks late, 58.4 frames a second; beside the clip (at thread priority -2) 34 of 172, 57.3; four a
tick, alone 220.8 frames a second at 1.34 ms of CPU a frame, beside it 162.9 at 3.63 ms (87% of a frame for a computer
four times slower). Its board was late a tenth of the time with no clip at all: what the step compares with drifts with
the other groups. So `clip-pace` measures the board alone both before the clip and at once after it and takes the
worse; at one frame a tick it holds the board beside the clip to no more late ticks than that, give or take 1% of
them, or to 95% of its frames a second; at four, to 85% of its frames a second alone, by the clock. (An earlier
version let the board's CPU time a frame fitting four times in a frame pass instead; it could not fail on a fast PC,
as a thread's CPU time does not grow while other threads keep it waiting for a core, so it went.) Linux is measured at
its gate.

Making a ten-second clip on this Mac: from a state five seconds before, 6.0 s (H.264), 14.5 s (VP8, libvpx's plain C
at about 57 frames a second on arm64: no NEON build); from power-on (2,800 board frames) 12 s. A clip at QoS utility
on a Mac loaded 7 times over waits: 212 s for the one from a state at a load of 75, and 300 s for one from power-on
at 59, so the self-test makes only `clip-pace`'s clip at the low priority (`ClipRequest::background`); the others,
which it only reads back, at a normal one (about 23 s each at a load of 75; the group 60 s on a quieter Mac, 341 s at
75).

### Not tried here

- **Windows** (`clip_win.cpp`): written against the Windows SDK's documentation on this Mac; built and run only by the
  gate. Media Foundation is loaded at run time (`mfplat.dll`, `mfreadwrite.dll`), so the program starts on an N
  edition and a clip there says to add the Media Feature Pack. The H.264 Encoder MFT (synchronous, software) is asked
  for High profile, unconstrained VBR at 10 Mbit/s, GOP 120, no B-frames, one thread; the AAC Encoder MFT 48 kHz mono
  128 kbit/s raw frames; the self-test reads back with the Source Reader (NV12, turned to RGB by the test's own BT.709
  conversion). The gate's run (two encoder threads then): the three clips 11.4-12.0 MB, made in 12.7-15.8 s; read
  back as 600 frames of 720 x 960, 9.9960 s, 60.024 frames a second as Media Foundation reports it, the picture at
  most 9.4 from the board's; the sound in step at both ends (0.00 ms). The AAC priming measured through Windows' own
  decoder was 0 (469 AAC frames out for 479,809 samples in, the first sample of the noise where it went in), so the
  edit list starts at 0, and the Source Reader gives all 469 frames (480,256 samples: it does not cut the sound's end
  to the edit list's length, 447 samples, under a frame). How a browser or a phone lines up Media Foundation's AAC
  is not checked: it takes the frames as the file has them, which Windows' decoder found in step (GUESS: in step
  there too).
- **Linux** with GCC and nasm: libvpx's x86-64 build and the WebM path compiled only with Apple Clang on arm64 here.
- **Discord and phones**: the files were not posted or opened on a phone; the MP4 is the shape iPhones and Discord
  play (H.264 High, AAC-LC, moov first, BT.709), as AVFoundation reading it shows for Apple's side.

## The rank story (the `rank-story` task, 2026-12-23)

What moved the rank in a credit, written down as the board runs (`app/src/rank_story.*`; nothing drawn yet). Found
and tried on the Mac only (Apple Clang); the C++ is plain standard C++ and the gates build it on Windows and Linux.

- **How the cause is told: by the instruction that writes the rank, and its caller.** In each program the stores to
  the rank's long word were found by its address in the literal pools (a small SH-3 disassembler over a dump of work
  RAM, scripts under local/, thrown away), then each store's routine read. Most go through two leaf routines,
  "harder by R4" and "easier by R4", called from everywhere; at those the cause is the caller's, the return address
  in PR as the routine is entered (watched too; the routines call nothing before their stores). A routine that ends
  by jumping to the shared routine (a tail call) leaves its own caller's address in PR, so each such `JMP` is watched
  as well and names the cause of the entry that follows it. **Every static call** of the shared routines is in the
  tables: the routine's address found in the literal pools (then the `JSR`/`JMP` through that register) and every
  `BSR` to it (local/sites.py), each call read for what it is. A PR in no table, or a store no rule names, counts as
  **unknown** (an indirect call no scan found), and so does any change of the rank in a frame that no watched store
  explains (a store missed); the story keeps how many of each and how much they moved it.
- **The first tables were only what the Mac's runs saw, and Windows played another credit.** The self-test's presses
  (the achievements', `ach_selftest.cpp`) call their generator twice in one argument list, `hold(dir, t + 3 +
  next(13), 5 + next(31))`, whose order C++ leaves open: Clang evaluates it left to right and MSVC right to left, so
  each system presses differently (Windows' `ach-off` credit ends at 4584 with 65950, the Mac's at 3734 with 43650).
  In Windows' Pink Sweets credit a caller seen nowhere here made the rank harder by 0x1000 at one frame (PR
  0x0C080D52). With the Windows order reproduced in local/presses.py (the second draw first), the self-test's clock
  and coin, the runner showed it at frame 4619 of that credit; Ibara's and Black Label's credits in that order had no
  call the tables did not name. Hence the static scan above, the tail-call jumps, and the cause `ship`. **The presses
  now draw in MSVC's order on every system** (the length, then the start, in two statements): the Mac gate failed
  `pink-ach-six` (boss_no_miss missing), `pink-gadgets` and `blk-gadgets` (a shot power change at frame 6891) on the
  Mac's own credit, the same with the rank story taken off the board (so not the watch), and all three pass with the
  order fixed, with Windows' numbers to the frame; so do rank-story, ach-off, ach-play, ach-records, ach-p2, boss,
  pink-ach(-plain), blk-ach(-plain), drop-ibara, drop-pink, drop-blk, drop-replays and the four session groups.
- **The machine's watch** (`Sh3::set_watch`, `Machine::set_watch`): a list of instruction addresses and a function
  called just before one of them runs, with the registers. The recompiler makes no code for a block that covers a
  watched address, so those instructions run on the interpreter's loop, which calls the watch where it would write a
  trace line (one flag tested per instruction, as the trace was). Setting a watch throws the recompiled blocks away.
  It reads, never writes: a credit's trace (Pink Sweets, the achievements' presses, 16000 frames, cache timing,
  recompiler) is the same byte for byte with and without the watch. The headless runner's research option
  `--watch-pc FILE PC[,PC...]` writes one line a watched instruction: frame, PC, PR, R0-R15, and the long word at the
  address in the store's Rn.
- **Verified for each game**: the runner with `--watch-pc` on its stores and `--watch` on the rank, cache timing,
  recompiler, over scenarios/long-play.toml's presses (18000 to 20000 frames) and the achievements' presses with
  continues (16000 frames): in every frame the rank's change equals the sum of the watched stores' changes. Ibara:
  every frame but 30 (the power-on clear of work RAM, before any credit); Black Label and Pink Sweets: every frame.
  The callers in the tables are every PR seen at the shared routines in those runs; none was left unknown.
- **Ibara** (rank 0x0C27DFF8, lower is harder; "Rank, medals, items and bombs" above): 0x0C05B770 sets it as a
  credit is set up (0x0C05B740, the difficulty's entry), then the first stage's step (PR 0x0C05B7AE, 0x100000 here).
  Harder through 0x0C060350 (store 0x0C06035E): time, the main loop each frame of play (PR 0x0C05A984, the long word
  at 0x0C393068, 16); shots (PR 0x0C0624CE the shot pressed, 16; 0x0C0628E4 a volley, 10 x its size; 0x0C066DC0,
  0x0C06700C, 0x0C0671D8, 0x0C067388, 0x0C06756C, 0x0C067774, 0x0C06797C the ships' weapons); bombs (0x0C0625F8,
  0x0C06264A, 0x0C062752, 0x0C062768, from the bomb routine 0x0C0625F0: 0x1000 to 0x10000); items (0x0C06B868 power
  0x1000, 0x0C06BB7E option 0x10000, 0x0C06D1B8 shot level 0x10000, 0x0C06D2A8 extend 0x80000, 0x0C06D394 bonus
  0x100-0x400, 0x0C06D3D8 bomb 0x20000, 0x0C06D4D8 piece 0x2000); medals (0x0C06BA8E, 0x100); enemies (0x0C0A9C98 an
  enemy's end with the ship near, 0x0C0A9D38 a point near the ship, near 0x1000; the tail call `JMP` at 0x0C0A666E,
  0x800 after 0x0C0A0E20 in the enemies' handlers, not seen run). Easier only through 0x0C060D60
  (stores 0x0C060D72, 0x0C060D74, up to the ceiling) as a life is lost (the table at 0x0C16D400). The store at
  0x0C0615F8 (0x0C0615D0, the rank by 3/5) never ran in any run: who calls it was not found, and it counts as unknown.
- **Black Label** (rank 0x0C297A3C, lower is harder, 0xFFFFFF easiest): 0x0C06D6FA (0x0C06D6E0) sets it and its
  ceiling to 0xFFFFFF as a credit is set up; no stage moves it, and there is no creep for time or shots. A ship that
  comes back puts it to its ceiling (0x0C06D300: lives). Harder through 0x0C071C90 (stores 0x0C071C9E, or 0 at
  0x0C071CB8), easier through 0x0C071CC0 (0x0C071CD2, 0x0C071CD4, up to the ceiling). Items: PR 0x0C07E1A4 (the
  pickup dispatcher's handlers, 0x80000), 0x0C07E4D8 bomb 0x400000, 0x0C07E5D8 piece 0x40000, and easier at
  0x0C07E468 (the roses bombs leave, 0x0C07E440: 0x80000 to 0x300000 — the only way bombs move it); medals 0x0C07D038
  (the medal's step x 0x20000); enemies 0x0C0A8FCC (the damage routine's death handlers), 0x0C0AE9A2, 0x0C0991BE,
  0x0C0993DE, 0x0C09F026, 0x0C09F248, 0x0C09F2B0, 0x0C0B02F8, 0x0C0B0718, 0x0C0B4C38, 0x0C0B4DE8, 0x0C0B5008,
  0x0C0933C8 (0x100000), and 0x0C0BBFF8, 0x0C0BC098 near the ship (0x1000 and amounts of their own). Tail-call jumps:
  items at 0x0C07CF18 (0x8000), 0x0C07D26C, 0x0C07E306 (0x80000), 0x0C07E3F4 (0x400000), each after 0x0C07D2E0 (the
  item taken); enemies at 0x0C090BFC, 0x0C093418, 0x0C096BA6, 0x0C098FC8, 0x0C09B886, 0x0C09EE68, 0x0C0A259A,
  0x0C0ACAEA, 0x0C0B0076, 0x0C0B4A6A (0x40000 and an amount of their own) and 0x0C0AE83E (0x800, as Ibara's). Those
  seen run (0x0C07D26C, 0x0C098FC8) came with the PRs the first tables had named items and enemies (0x0C07E1A4,
  0x0C0A8FCC, 0x0C0AE9A2).
- **Pink Sweets** (rank 0x0C453AB0, lower is harder): 0x0C0725FC sets it as a credit is set up, then the first
  stage's step (PR 0x0C07264E; 0x280000 in the self-test's credit). Harder through 0x0C0781A0 (store 0x0C0781AE):
  time (0x0C071BAE each frame of play, 16); shots (0x0C08C7C0, 0x0C08CD9A, 0x0C08D376, 0x0C08D90E, 0x0C08DC6A,
  0x0C08E2C2, 0x0C08ECD2, 0x0C08FBEE, 0x0C090546, the ships' weapons: 10 to 60; the tail call at 0x0C08F232, 6);
  items (0x0C082C76 power and 0x0C0830A6 option 0x4000, 0x0C084716 1UP, 0x0C0847D4 bonus 0x100-0x400; the options
  kept, 0x0C081190, 10 a frame for each option of each player (its slots at 0x0C453630), by the tail call at
  0x0C08120A from the main loop: in play PR 0x0C071FBA, before play PR 0x0C070B2E with 0, which the first table had
  taken for time); medals (0x0C082F3E, 0x100); bombs (0x0C0980FC the rose readied, 64 a frame; 0x0C0985C2 let go,
  0x8000); enemies (0x0C0885C8, 0x0C088778, 0x0C088898 near the ship, 0x400; 0x0C0F2A0C, 0x0C0F2980 from the
  enemies' code, 16). **Ship** (a cause Pink Sweets alone has): the speed changed (0x0C07A850, button 1 and button 2
  both pressed within five frames: bits 0x10 and 0x20 of +0x271 of the player's block and the four bytes after
  +0x274), 0x4000 by the tail call at 0x0C07A926; and, in player 1's ship routine (0x0C080C70 on, which calls the
  movement 0x0C07A600 and the speed 0x0C07A850), with options held (+0x290, which the option pickup adds to at
  0x0C083260), bit 0x20 of +0x273 and +0x28C at most 7, a state from the table at 0x0C10855C into +0x28B (which the
  weapons' code reads) and 0x1000, PR 0x0C080D52; its twin at 0x0C080394 by the tail call at 0x0C08041C. GUESS: that
  is the options' formation changed by button 2; what the press is exactly was not looked for. Easier through
  0x0C078EA0 (0x0C078EB2, 0x0C078EB4, up to the ceiling) as a ship is lost (0x80000 to 0x200000; its one caller, PR
  0x0C07EB38, a table at 0x0C1084D8 by the ships in stock). The store at 0x0C079A32 (the rank by 3/4) never ran:
  unknown, as Ibara's 3/5.
- **The story's rules.** A credit begins when, within 180 frames of a Start press, the set-up store runs (the story
  starts from the value it stores) or a player comes into play; it is split into stages by the game's stage counter
  (the gadgets' fields: stage = counter - 1 from 2), and ends when nobody is in play and the counter is below 2 after
  play. Each frame each cause's net change is kept. What the callers that act every frame do creeps, kept summed by
  cause in a sample every 15 frames with the rank: time and shots in every game, and in Pink Sweets the options kept
  (10 a frame for each, as long as one is held: 3483 frames running in one credit) and the rose readied (64 a frame,
  up to 60 frames running). Creeping is the caller's, not the cause's: an option taken is still a moment of items.
  The rest of a frame's change is a moment (frame, cause, change). For each stage and the credit: what each cause
  added and took, and the three moments that moved it most. A loaded save state leaves the story incomplete; only a
  whole credit's story is saved.
- **Saved small beside the record**: `<replay>.rank`, the text "rank-story 1" (counts, credits, stages with sums,
  moments, samples with their creeps that are not 0) compressed with miniz behind a 4-byte length; 2.3 to 7.6 KB for
  the self-test's 11000-15000 frames (Pink Sweets' 10.6 KB and 2013 moments before its options kept and rose readied
  went to the samples, 7.6 KB and 576 moments after). Deleting a replay deletes it. It is computed again from the replay alone (`rank_story_of_replay`).
- **Cost**: the watched instructions' blocks run on the interpreter, a handful of instructions a frame. Ibara, 14000
  frames on the recompiler: 1.49 and 2.06 ms a frame without the watch (two runs), 1.68 with the stores watched:
  within the noise; later, the Mac busy with something else, 89 s without a watch and 103 s with the stores, the
  entry and the jump watched and every hit written out as a line of registers. **On the interpreter** (the engine a
  player may choose, and the fallback without executable memory) every instruction comes to the watch: first it
  scanned the list of watched addresses at each, and Pink Sweets' 4000 frames (the achievements' presses, cache
  timing, `--engine interpreter`) took 34.4 s with the watch against 26.6 s without (+29%). Now `Sh3::observe` is
  inline and asks a 4096-bit filter of address bits 1-12 first, so only instructions that share those bits with a
  watched one scan the list: 34.2 s against 33.9 s (+1%; and 36.3 against 33.8 in a run before, the Mac busy), the
  watch's log the same byte for byte. With no watch the filter is empty and nothing else changes; the machine checks
  (with the Mac's clock shifted, above) and the pace cases pass.
- **The self-test**, group `rank-story` (90 s on an idle Mac, 70 s on Windows; 232 s on the busy Mac, the games side
  by side): each game's credit with the achievements' presses from 1500, a continue every 180 frames, to 300 frames
  into stage 2; for Pink Sweets also button 1 and button 2 pressed together five times in the shot's gaps (frames
  52-55 of each 60, from 1000 after the coin, every 1200), for the ship. At every stage's end the sum of the causes is
  the rank's change to the last unit (RAM read each frame), no unknown caller and no unexplained frame; each cause of
  the game moved it at least once; no cause makes a moment in more than 30 frames running (enemies, the longest, 7
  here and 10 in Windows' order); the story told again from the saved replay, and read back from its file, is the
  same. Measured with the presses as every system now makes them: Ibara 12279 writes, 124 moments; Black Label 107
  writes; Pink Sweets 26450 writes, 459 moments, ship -0xC000 (the options' formation at 0x0C080D52 among it); unknown
  0 in all three. And in the group `ach-off`, `rank-story-saved`: the program's own credit (start 22, to its game
  over) left `<replay>.rank` beside its replay as it ended (1708 bytes, frames 1630-4660, 3404 writes), whole, its
  causes adding up, nothing unknown.
- **`ibara check` on a Mac fails at the clock read, whatever the runner.** Every RAM case fails at the frame the game
  copies the clock (Ibara 33, Black Label 43, Pink Sweets 41). Here `oracle.clock_text()` gives the reference clock
  (2005-03-22 12:00 UTC) as 06:00; given 07:00 instead (a script under local/ calling the check's own
  `runner_trace`, `read_trace` and `first_difference`, nothing cached), every case of m1, m2, regress, blk and pink
  matches its reference; m0 and the pace cases pass as they are. `checks/harness.toml` needs MAME and was not run
  here. GUESS: the references were made on Windows, whose `time.localtime` applies today's daylight-saving rules to
  2005 (it began on 13 March under them, on 3 April in 2005), where macOS's time zone data has 2005's own.

## From a press to the picture (the `input-delay` task, 2026-12-23)

Measured on this PC (Windows 11, the program's own loop, `RoseGardenCheck.exe --selftest`, group `input-delay`; every
number below is in `OUT/input-delay.json` of a run). The window is hidden there, so the display is a made-up one
(`SimClock`, `app/src/pacing.h`): the program's own clock plus the time a present waits, refreshes every 1/60 or
1/144 s, the swap chain one picture deep (a picture handed waits for the next refresh; a second one handed before it
is shown waits for the first). Its time is the loop thread's own time on a processor (`thread_cpu_ns`: the
thread's cycles on Windows, `CLOCK_THREAD_CPUTIME_ID` elsewhere) plus the waits it asks for, so the self-test's other
groups, run side by side, do not stall it (by wall time they did: loops of up to half a second); alone, the numbers are
the same either way. Presses are real key events of player 1's D (the bound key, through SDL's queue, the
program's own input path), at times spread over the refresh by the golden ratio, 40 or so a configuration. For each:
when the loop read the controls, when its board frames were done, when the picture was handed to the renderer, when
the present returned, and the refresh it is shown at.

**The time from a press to the refresh that shows the frame that took it** (mean, 95th percentile; one run):

| loop | 60 Hz, vsync | 144 Hz, vsync | 60 Hz, no vsync |
| --- | --- | --- | --- |
| before (frames due when the loop came round, the present waiting) | 41.6 ms (2.49 refreshes), 49.4 | 22.0 ms, 29.1 | 11.1 ms, 19.0 |
| now, the display's refreshes known | 12.1 ms (0.72 refreshes), 19.8 | 12.8 ms, 17.6 | 10.4 ms, 18.0 |
| now, the refreshes only learnt from presents | 13.6 ms, 21.8 | | |
| now, run-ahead 2 | 21.5 ms, 40.8 (the picture 2 frames on: the game's answer 33.3 ms sooner) | | |

The owner's Mac (Apple Silicon, the same group there, its board frame 5 ms): before 41.1 ms, 48.8 at 60 Hz; now
17.1, 24.6; refreshes learnt 22.5, 33.1; no vsync 15.8 before, 13.7 now; run-ahead offered up to 1 there (27.2 ms to
its picture, one frame on: the game's answer 10.6 against 17.1 without). By wall time its hidden window's presents
took 2–3.5 ms; by the thread's time 0.6.

- **Before**, at 60 Hz: the controls were read on average 8.3 ms after the press (the loop comes round once a
  refresh), the board took 2–3 ms, and then the present waited 14 ms for a refresh and the picture another 16.5 for
  the one after: the loop ran just after a refresh and handed its picture behind the one still waiting, so every
  picture was a refresh late. At 144 Hz the waits are shorter but the same in kind (3.2 refreshes).
- **Now** (`Pacer`, `app/src/pacing.cpp`): the loop plans for a refresh. It reads the controls and runs the board's
  frames due by that refresh (by the board's clock, 60.024 Hz nudged by at most half a percent to keep the sound's
  queue where it should be, as before) as late as that refresh can still be made: the lead is the third longest of
  the last two seconds' loops (read to picture handed over), plus a present's usual time (the median of the last
  two seconds', 0.1 ms here, 2–3.5 ms on the Mac's hidden window), plus 1 ms; so one slow frame that comes back is
  allowed for and a single stall of the system is not carried for two seconds. It never plans for the refresh the
  last picture is shown at (a late picture would otherwise push every one after it a refresh late), and never gives
  up a refresh that would carry a new picture for more room (at 60 Hz every refresh gets one: with a lead longer than
  the time left, the loop starts at once and tries; at 144 Hz it may take a later refresh within the same board
  frame). It hands one picture a loop and waits once, before reading (the present then finds the refresh free and
  does not wait). A present counts as having waited only when it took half a millisecond more than usual (the Mac's
  presents, slow without waiting, were taken for waits at first and cost a refresh each). The read is 8–9 ms after
  the press on average (half a board frame: a press waits for the next frame either way), the board 2 ms, the present
  0.1 ms, and the picture is shown 1.7 ms later. 60 Hz: 29.5 ms less than before, 1.8 refreshes.
- **Vertical sync off**: each board frame when the board's clock says, the controls read just before; the picture is
  presented at once (and tears). It was nearly this already: 10.4 against 11.1 ms.
- **No display clock** (the system gives none: Linux, macOS, or Windows when DWM's timing call fails): the refreshes
  are learnt from presents that waited (13.6 ms here, 28 ms less than before). Until a present has waited, the loop
  runs as before. On Windows the refreshes come from `DwmGetCompositionTimingInfo` (checked against the display's
  mode, ±3%). On a real Mac a Metal present may not wait at all (the wait comes when the next drawable is taken, in
  the next loop's drawing), so there the loop may stay as before: only a camera or Instruments on that Mac can say.
- **Nothing dropped**: over every configuration every board frame ran once and in order, as many as the board's rate
  gives for the time (240 in 240 by the rate), and each loop's picture at a refresh of its own. A picture late for its
  refresh is a stall of the computer (1 of 239 loops in one run at 60 Hz and at 144 Hz, here with a person using the
  PC; 4 of 231 on the Mac): its frames are still all shown, the next loop takes two.
- **The board's frames** are as before: the same inputs at the same frames (input is still applied a board frame at a
  time), the sound without gaps (the rate's nudge unchanged), replays unchanged (a replay plays its recorded inputs
  frame by frame whatever the loop's timing, and run-ahead never runs for one).

**The game's own frames before it answers** (`input-delay-game-frames`): from a state in play, the ship pushed from a
frame on and not: the picture first differs 2 frames after the frame whose input has the press (that frame's own
picture is frame 0). That is the board's own: the machine computes MAME's frames bit for bit (the reference
check), so MAME's picture answers at the same frame. So the press is seen on screen, at 60 Hz: before 41.6 + 33.3 =
75 ms; now 12.1 + 33.3 = 45 ms; with run-ahead 2, 21.5 + 0 = 22 ms.

**The sound**: the board's sound is queued `latency` ms ahead of the device (Settings > Sound, 50 ms by default, the
queue kept there by nudging the board's rate), and SDL's device has its own buffer on top, which the program does not
see (GUESS: about 10 ms in WASAPI's shared mode). So a press is heard some 50–60 ms after its frame, unchanged by this
task (a shorter queue is the player's choice on that page). With run-ahead the sound heard is that of the frames run
ahead, so it too is that many frames sooner.

**What cannot be measured without a camera at a real screen**: the time from the refresh to the light (the display's
own processing, from a few ms on a gaming monitor to 30+ ms on a television), where on the screen the ship is (scan-out
takes the whole refresh, top to bottom), the keyboard's or pad's own scan and USB polling (1–8 ms), Windows' delivery of
the event to SDL, and what DWM really does with the program's swap chain on that display. SDL's Direct3D 11 renderer,
which the program uses on Windows, already asks for a frame latency of 1 (`SetMaximumFrameLatency`) with two buffers,
but uses the older blt model (`DXGI_SWAP_EFFECT_DISCARD`): in a window or borderless full screen DWM composes it, which
may add a refresh that the made-up display does not have (exclusive full screen, or a flip-model swap chain that DWM
can promote to independent flip, does not). SDL's Direct3D 12 renderer uses the flip model; switching renderers was
not done here, as its behaviour can only be judged with a camera or PresentMon on the owner's display.

**Run-ahead** (Settings > Game, Off / 1 frame / 2 frames, `settings.toml` `[game] run_ahead`, off by default): after the
loop's real frames, the board is quick-saved, runs 1 or 2 frames more with the buttons held now, its last picture is
shown and the sound of those frames heard, and it goes back. The real frames are never touched by it: the credit is
the same, frame for frame, and stays plain (not Casual) with it on.
- **Quick state** (`Machine::quick_save` / `quick_load`, `runner/machine_state.cpp`): the fields a save state holds,
  but the large memories (work RAM, cache RAM, video RAM) copied only where written since the last save or load (a flag
  per 4 KB page, per 256 pixels of video RAM, set by every write: about 1.3 MB a frame in play, against some 160 MB
  for all of them). The CPU-timing code model is not copied: from the save on its changes are kept (`ShDrcCode::mark`), and going
  back cuts off the entries compiled since and undoes its hash table's changes (it only grows while the CPU runs; after
  a reset or a load inside the frames run ahead it is put back whole). The recompiler forgets only the blocks made from
  the entries cut off (`Engine::code_cut`); at first it forgot every block on each such load, which with the cache
  timing (the model changes in about half the frames run ahead) made a frame run ahead cost 20–50 ms.
- **Exact**: `ibara-headless --run-ahead N` runs it after every frame; over the long play (6000 frames, the recompiler,
  both timings, fixed power-on clock) the trace (every frame's work RAM, picture and sound) and the sound file are byte
  for byte those without, for 1 and for 2. In the program, `run-ahead-exact` plays 240 frames with changing presses
  three times from a saved state: every frame the same with 1 and 2 as without, the picture shown after frame f that of
  frame f+N wherever the buttons stayed, every frame's sound heard once (none missing or twice, also as it turns on).
  The rank story's instruction watch (`Machine::set_watch`) is muted over the frames run ahead (`Machine::mute_watch`:
  the instructions stay watched, so nothing the recompiler made is forgotten), else it would count their rank writes
  as played; the same step checks it saw the same writes in each frame with 1 and 2 as without.
- **What it costs here** (cache timing, the program's default, recompiler; frames 300–6000 of the long play): a board
  frame 2.1 ms (p99 4.8); with run-ahead 1 the frames run ahead and the quick save and load 3.3 ms more (p99 10;
  frames run ahead cost more than real ones: the recompiler makes again what it made from code the board went back
  over); with run-ahead 2, 4.6 ms more (p99 9.1). A quick save and load is 0.3–0.4 ms.
- **On a computer four times slower** that is 8.5 ms a frame without, about 25 ms with 1 and 27 ms with 2: neither
  holds 60 frames a second (16.7 ms, of which the program allows itself 85%). So the row says it needs a fast computer,
  and the program offers only what holds on the computer it runs on: it measures a board frame, a frame run ahead and
  the quick save and load as it plays (`App::run_ahead_most`); where 2 does not fit, the row offers 1 and says 2 needs a
  faster one; where neither does, it offers none and says so. On this PC both hold with room (6.8 ms of 16.7 for 2).
- With run-ahead on, the loop's work is longer, so it starts sooner (lead 11 ms against 4): the time to the picture
  of the frame that took the press is 9 ms longer, but that picture is already 2 frames on, so the game's answer is
  seen 24 ms sooner than without. The self-test measures it with as many frames as the computer offers (2 here, 1 on
  the Mac); `run-ahead-exact` checks 1 and 2 whatever is offered.
## The ghost (the `ghost-engine` task, 2026-12-23)

Found on the Mac with `ibara-headless --ram-window` dumps and `--poke`, on the recompiler with the cache timing, and
checked against pictures of the ship held at each side of the screen.

- **The ship's place.** In player 1's block (the gadgets' `player`), two 16.16 numbers: up the playfield (the board's
  x; the upright picture's row is 319 − up) and across it. Ibara and Black Label: up at +0x10, across at +0x14; Pink
  Sweets: up at +0x18, across at +0x1C. Across runs 368 to 656 between the clamps (the ship starts at 480).
- **The pan.** The playfield is wider than the screen and pans with the ship: a 16.16 for the playfield's across at
  the screen's left edge, 352 to 432 (392 with the ship at 480). Ibara `0x0C3929E0`, Black Label `0x0C3C4048`, Pink
  Sweets `0x0C5BFF8C`, found as the one word that moves with the ship's across between the clamps and checked by
  pictures: the upright column is across − pan (16 at the left clamp, 224 at the right), in all three games. A ghost
  is drawn with the present credit's pan, so it sits where its ship would be on the present screen.
- **Bombs.** The player block has no flag for a bomb in progress: the bomb is an object in a pooled region (about
  `0x0C2179xx` in Ibara), which slot depends on what else is out. The track uses the achievements' rule (whole bombs
  down, or pieces down without making a bomb; Pink Sweets: a full shield to nothing with the ship on), in play in both
  frames and the score not lower, and the follower shows a ghost as bombing for 120 game frames after it.
- **Marks.** The stage as the gadgets read it (Ibara's counter 2 is stage 1; Pink Sweets' stage byte only in a stage's
  scene); a boss's coming and end from the gadgets' boss watch, fed from power-on, its core's slot and generation
  telling one boss from the next (Pink Sweets' stage 1 has two). Order inside a frame: a boss's end (it belongs to the
  stretch before), a stage's start, a boss's coming. Every mark keeps the track's frame, the game's frames from the
  credit's start (the frame counter, still in slowdown) and the score.
- **Credits.** A credit is followed from a stage's start: its beginning (stage 1 after 120 frames or more out of the
  stages: the title, the ship select), or, on a board taken up inside one, its next stage's (its times from the start
  then unknown). It is over once the board has been out of the stages 120 frames (a game over not continued: the
  counter goes back once the continue's count has run out; the ending), and the next credit is followed from nothing:
  marks, boss numbers, game frames. A track is its replay's first credit alone, up to its last frame in the stages.
  Pink Sweets' stage byte reads 0xFF for one frame as a stage is set up (earlier in this file): a credit does not end
  there. GUESS: nothing inside a credit leaves the stages for two seconds; through a continue the counter stays (the
  achievements' tracker counts continues inside the credit), and the self-test's credits go from stage 1 to 2 in all
  three games without a break. Before this the ghost's first version ended a credit only after 30 s out of play and
  the stages and told a new one by its stage differing from the last; a reviewer found that a second credit in the
  stage the first ended in was never seen, and that the recorder lost its game when it started again (it reset
  itself from its own name).
- **Following.** Each credit of the present is followed afresh (the recorder counts the credits it followed; the
  follower starts again when the count moves). The present's marks are matched to the ghost's by kind, stage and
  boss number; from the last match both go on by game frames, so time lost in slowdown on one side is not held
  against the other. If the ghost reached the present's next mark sooner it goes on along its run past it (ahead);
  past its end, or with no matching mark, it is over. At each mark: the difference in score and in game frames from
  the start.
- **The file.** `RGGHOST\0`, format 1, the body's sizes, a deflated body (miniz), a CRC-32 of all before it. Frames
  store a flag byte (ship state, bomb, shot, the counter's step) and the place as same, a 4+4-bit step or two 16-bit
  numbers. Measured in the self-test's credits: Ibara 8.5–9.0 KB for 11,720 frames (0.73 bytes a frame), Black Label
  13.7–15.2 KB for 9,190 (1.50), Pink Sweets 6.8–7.0 KB for 13,501 (0.52): an hour at the worst of them is under
  350 KB; files over 1 MiB, bodies over 8 MB or tracks over 216,000 frames are refused. The parser checks every count,
  range and order, that the first mark is stage 1 at frame 0, that each mark's game frames and score are the track's
  own, and that nothing trails. A track is written only when those same checks read it back the same.
- **The self-test (`ghost`).** For each game two credits from a press generator (seeds 1 and 2; coins at 1500 and
  1523, continues), each to its stage 2: Ibara's first beats the boss (frame 12645) and reaches stage 2 at 13233; the
  tracks are made by two `GhostJob`s from replay files, read back and compared. Each credit is then played against
  the first's track: against itself the ghost is in the same place in every frame with a score difference of 0;
  against the other the ghost is checked against the first credit's own memory at the aligned game frame. Ibara's
  second credit against the first: the boss came +119 game frames and +7,630 points, was beaten −349 and −9,140,
  stage 2 −349 and −8,540; Pink Sweets' ghost is ahead for 2,431 frames (it beat both bosses sooner). The group took
  110 s on the Mac while other jobs ran (tracks made in 40–46 s on two threads, followed in 46–55 s); 215 s on a
  busier Mac after the merge with the rank story (100–119 s and 73–83 s), every number in its notes the same. The
  `ghost-files` step refuses 1,007 damaged, cut, random, too-new and foreign files (and real tracks of other games)
  with the right words, and fuzzes 200 more re-summed ones, each either refused or read back the same (35 read whole).
  C++ built and run with Apple Clang only here; MSVC and GCC are left to the gates.
- **The self-test (`ghost-again`).** One Ibara board played live and recorded as a replay: a credit (seed 1, coin at
  1500, no continue) from frame 1881 to its game over, its last frame in the stages 5550; 600 frames later a coin and
  Start, and the second credit from frame 6533, in stage 1 again, played 1,500 frames (8,033 in all). The counter went
  back to none 5551 and stayed so until the second credit: no break of 120 frames inside the first. The replay's track
  (made live, and again from the file on a worker thread, and read back) is the first credit alone, 3,670 frames.
  Followed from power-on: the ghost of itself through the first credit, over exactly 120 frames after its last in the
  stages, no ghost for the 863 frames until the next, then the second followed afresh (credit 2, game frames from 0,
  its stage 1 matched to the ghost's). A follower taken up 600 frames into the first credit shows nothing until the
  second begins, then the same as the other in every frame. 53 s here.

## Enemy bullets (the `bullets-found` task, then `bullets-screen`, 2026-12-23)

Can enemy bullets be told apart, reliably, to outline or recolour them over the finished picture? **Yes, in all three
games, to the bar the owner set on 2026-12-23**: no bullet that can hit is missed, none goes unmarked past its first two
lists, and over the 60,000-frame credit another thing is marked in at most 2 lists in 1000 (Ibara 1.20, Black Label
0.64, Pink Sweets 1.28; numbers below). The first bar, 1.5 in 1000, was not met by any game (1.2 to 1.6) until strays
were held back (below); the owner then offered the setting in all three. Settings > Display, **Enemy bullets**: Off
(the default), Outline (lime green), Colour (violet). The part that knows is `app/src/bullets.*` (`BulletFinder`,
`draw_bullet_marks`, `bullet_layout`: each game's layout `offered`); the program's use of it `app/src/bullet_view.*`
(`BulletView`, the row's picture `BulletStill`) and `app_bullets.cpp`; the measurement `app/src/bullets_tally.*`, run by
the self-test's group `bullets` and by the research tool `bullet-survey` (`app/tools/bullet_survey.cpp`, not shipped).

- **The pools** (big-endian records in work RAM; flags at +0, 0x80000000 in use; kind at +0x10; the sprite's frame
  pointer at +0x1C, its low 28 bits in work RAM; a hit-box list pointer at +0x20). Each is the one the game's own
  player-vs-bullet collision walks, read in its program:
  - Ibara: 256 records of 0x54 from 0x0C27E0FC; the collision at 0x0C05F460 loops 255..0 and takes those with
    0x10000000. Place (16.16) at +0x28 (up, the board's x) and +0x2C (across), velocity at +0x30/+0x34, state at +0x08.
    The playfield pans: the across on screen is the record's less the long at 0x0C3929E0 (16.16).
  - Black Label: the same routine at 0x0C06EF40, its pool at 0x0C297B40 (the literal at 0x0C06F17C), the pan at
    0x0C3C4048 (Ibara's address + 0x31668, as for its other variables; it pairs every bullet, so it is right).
  - Pink Sweets: 2048 records of 0x90 from 0x0C4541B4 (cleared at 0x0C088370, given out at 0x0C0880F0); the collision
    at 0x0C076E60 takes those with 0x00800000 (the literal at 0x0C07710C). Place at +0x30/+0x34, velocity at
    +0x38/+0x3C, the pan at 0x0C5BFF8C (the bullets' move at 0x0C0E82F0 drops one more than 0x80 from pan + 0x78).
  - Not bullets: Ibara's pool of 0x38-byte records at 0x0C275E1C (debris, sparks), its items at 0x0C38C064, its enemies
    at 0x0C26CD40 (0xB4). Until the game first clears its pool at boot, the pool's memory holds program bytes: a record
    with a kind above 0xFFFF or a place beyond 2048 is skipped.
- **The sprite's frame** (10 bytes at the pointer): a word, the cell (high byte a page, low byte a row), the corner from
  the place (two signed bytes), width and height less one (a byte each), a word. The draw lies in that box, a pixel
  before to two after (the game rounds the place its own way); it may leave out the frame's empty rows or columns (a
  24 x 24 frame drawn 24 x 16, 8 x 24, or in two pieces). GUESS: the cell's page is a column of video RAM and its row
  that many pixels down, the column wherever the stage loaded the page: true of every pair measured in the three games
  (the check below rests on it), not read in the drawing code.
- **The draws** (`runner/cv1k_blitter.h`, `DrawRecord`, logged when asked, not part of a state; `ibara-headless
  --draws FIRST LAST FILE` writes them, format in `runner/main.cpp`). A frame's list is made from the pool as the frame
  before left it and shown at the end of the frame after (double buffering: the buffer drawn is the clip corner, the one
  shown the scroll registers). Bullets come near the end of the list, one after the other in the pool's order, before
  the score. A list of a few draws (Pink Sweets' "game over", one draw) adds to the picture before: under 32 draws the
  buffer keeps its bullets (GUESS: 32; a field takes hundreds).
- **Pairing**: for each record, the draws in its frame's box at least a quarter of its size are its candidates; of them
  the run that best follows the pool's order is taken (a step to the very next draw free, a skip on 2, a step back 4, a
  draw smaller than the biggest in its box 1, a draw in the blitter's mode 1 or 4 (attribute & 7) 4 more: of the marks
  over the credit such draws were nearly all other things (Black Label's 0x1f04: 3 right), the blended 0x..07 glows
  mostly bullets (Ibara's 0x1307: 36,597 pairs, 44 wrong), so only modes 1 and 4 cost; a sole candidate is still
  taken). The biggest-in-the-box alone took the score's digits (8 x 8, drawn over
  bullets near the top) and the bomb icon; the last-in-the-box alone took the HUD drawn after; a centre-within-a-pixel
  rule missed bullets as they appear (their glow is offset 4 or 5 pixels). Asking a draw to cover half its frame, or
  letting a box take no draw, lost tens of thousands of real bullets (drawn small): not done.
- **Strays held back** (`BulletFinder`, `set_hold_back`, on by default; `BulletPairing::held_back`, `kHoldMost` = 2).
  A draw wrongly taken is nearly always a source the bullet's slot has not been drawn from: a glow, a digit or an item
  in the box of a bullet the game did not draw that list. So each slot keeps the last 4 sources (the cell's page and
  the draw's x in video RAM) it was marked from, and the source taken in the list before. A draw from a source in
  neither is held back, not marked, **only in the bullet's first 2 lists** (its age counted per slot from when the slot
  is given out, or the record can first hit, or the finder forgets); from its third list it is marked whatever its
  source. (A first version held at any age, for 2 lists in a row: a bullet whose animation steps between sources not
  yet in the 4 was then unmarked every other list in mid-flight, which the tally, counting runs, did not see. The
  review found it.) So a bullet that can hit is unmarked at most over its first 2 lists; the tally counts every list in
  which a visible bullet that can hit, older than 2 lists, is held back or has no draw (`held_long`, with
  `bullets-*-unmarked.txt` naming each): none in any game, in the stretches or over the credits. Held back: 1,149, 714
  and 1,355 pairs over the stretches; 24,596, 28,967 and 34,200 over the credits (under 2%). The finder for a still
  under the pause menu (`BulletView::look_ahead`, a fresh finder over 2 frames) holds nothing back: it has no lists
  before. What the hold and the mode cost save: the lists with a draw wrongly taken over the credits fell from 94, 73
  and 89 to 69, 37 and 74 (below); with the hold alone (no mode cost) 91, 54 and 76.
- **New bullets not drawn yet**: in Pink Sweets a burst a boss fires (up to 32 records at one place, slots 0 up) is
  made after the frame's list: in the pool, not in the picture. A record whose slot was free the frame before and that
  has no draw is not marked and not counted missed (`unseen`): 557 to 775 in a 60,000-frame credit; those looked at (the
  long-play's frame 3716, the credit's 9080: no draw anywhere near) are absent from the picture.
- **The check of a pair**, asking nothing of places: the draw's source must lie in a bullet's picture in video RAM
  (the column of its page where draws of that page came from, as wide as its widest frame, 256 rows give or take a
  frame). A draw of another bullet's picture (bullets on top of each other, a missile of three records) counts as right:
  it marks a bullet. Every draw the finder marks is judged: of a bullet placed past an edge too, where its draw reaches
  the screen (3,511 of 91,811 marked pairs in Ibara's stretch). A draw held back marks nothing and is not judged, but
  where the pages lie is learned from it too: learned from the marked pairs alone, the purple spear Ibara fires once
  (frames 5991-5993) was judged wrong again. Ruled out on the way: one source per cell (pages move between stages,
  animation steps ±16 rows), the order in the list (34,646 right pairs were off the longest run), a sheet corner per
  cell (24-pixel cells are not laid out by the cell's bytes).
- **Where a page lies is learned from the pairs it judges**, so a wrong source taken often enough would be learned
  and counted right. A place (x, y less the row) is proposed by 3 draws, and learned only where those were at 3 places on
  the screen, or where 3 bullets (slot and cell) of the page were drawn from inside its column: a wrong draw taken for
  one still bullet frame after frame (a digit of the score under it) is one bullet's at one place. Each test alone judged
  real bullets wrong (pictures looked at): 3 bullets alone, a kind fired once (Ibara's purple spear: 13 lists in 7,974)
  and large frames drawn in a piece leaving out their empty rows; 3 places alone, bullets standing still and the glow
  Pink Sweets draws where bullets appear (pieces of one picture, x 2392-2440 of video RAM, for bullets of every page: 72
  lists in 8,999).
- **Measured** (cache timing, the recompiler; `local/` scratch). First, before strays were held back, with
  `bullet-survey`: inputs the scenarios', and a credit of the achievements' presses put on again by a coin and Start
  every 180 frames, 60,000 frames, through each game's bosses, judged by the 3-draws rule, and the draws of bullets
  placed past an edge not judged:

  | | stretch | bullets that can hit, on screen | missed | lists with a draw wrongly taken |
  |---|---|---|---|---|
  | Ibara | long-play, 18,000 | 51,985 | 0 | 5 of 17,272 (0.29 in 1000) |
  | Ibara | credit, 60,000 (the most 148 on one screen) | 973,674 | 0 | 58 of 58,903 (0.98) |
  | Black Label | blk-long-play, 18,000 | 47,917 | 0 | 7 of 17,358 (0.40) |
  | Black Label | credit, 60,000 (215) | 1,209,580 | 0 | 73 of 58,907 (1.24) |
  | Pink Sweets | pink-long-play, 18,000 | 46,289 | 0 (19 unseen) | 7 of 16,700 (0.42) |
  | Pink Sweets | credit, 60,000 (549) | 2,052,566 | 0 (557 unseen) | 32 of 59,042 (0.54) |

  Then the credit the self-test's group plays today (the same scheme, other presses), frames 2000 to 60000
  (`ROSEGARDEN_BULLETS_TO=60000`, `ROSEGARDEN_SELFTEST_GROUP=bullets`, run once by hand on the Mac), every mark judged:
  before the hold, Ibara 94 lists of 57,514 (1.63) and Pink Sweets 89 of 57,892 (1.54); with it (the finder as it
  ships):

  | | bullets that can hit, on screen | held back | missed | unmarked past 2 lists | lists with a draw wrongly taken |
  |---|---|---|---|---|---|
  | Ibara (the most 180 on one screen) | 1,348,576 (and 56,220 marked draws of bullets past an edge) | 24,596 | 0 | 0 | **69 of 57,514 (1.20 in 1000)**, 90 draws |
  | Black Label (217) | 1,537,264 (47,944) | 28,967 | 0 | 0 | **37 of 57,509 (0.64)**, 52 draws |
  | Pink Sweets (352) | 1,796,982 (104,141; 775 unseen) | 34,200 | 0 | 0 | **74 of 57,892 (1.28)**, 93 draws |

  The draws still wrongly taken are other things in the box of a bullet the game did not draw that list, drawn from a
  source the slot had been marked from, or past the bullet's first 2 lists: plain draws (Ibara's 0x1100: 777,867
  pairs, 45 wrong), blended glows (attributes 0x..07; Ibara's from x
  4136-4160 and 6176-6256 of video RAM), the score's digits (8 x 8 from about x 1700, y 0: Black Label's frames
  11838-11840), Pink Sweets' pieces from x 640 of video RAM (frames 15367-15379); of bullets past an edge 1. Telling the
  rest apart would take the drawing code's own say of what a bullet's draw is (its attribute, the page's place), not a
  rule learned from the play. A later change to the pairing should re-run the three credits (as above; writes
  `bullets-*-wrong.txt` with each draw wrongly taken and `bullets-*-unmarked.txt` with each bullet unmarked past 2 lists;
  `ROSEGARDEN_BULLETS_SHOOT=F1,F2` pictures those frames; the wrong file ends with the marked pairs by the draw's
  attribute). A bullet's age in the tally starts again where it cannot hit, as the finder's does.
- **In the program** (`BulletView`, `App::update_picture`). With the setting on, the machine logs its draws, the finder
  pairs each list with the pool, and the marks are drawn on a copy of the game's picture; that copy goes to the screen.
  The board's own picture (`upright_`) is never touched, so the native-size screenshot, a replay's and a record's
  picture are plain; the scaled picture shown, the pause picture and replays as they play are marked. The marks are in
  the game's pixels before the texture, so every scaling, filter, rotation and the upright screen treat them as the
  game's own. With run-ahead of 1 frame the picture shown is the buffer the last list drew (`BulletFinder::drawn`); of 2,
  a copy of the finder is paired with the first list of the frames run ahead (`before_ahead`, `after_ahead`). A frame
  that does not follow the last (a state loaded, a replay restarted, the game stopped) forgets the bullets: no marks
  until a list after it is paired. A change of look under the pause menu redraws the frozen picture at once. Turned on
  there with the marks off in play, the finder knows no bullets of the frame paused on (its list was not logged): the
  Display page then runs 2 frames ahead and puts the board back (`look_ahead`, `ibara::RunAhead`, a fresh finder), and
  the frozen picture shown is that one, marked (`App::draw_paused_ahead`); `upright_` stays the frame paused on, and
  play goes on from it.
  The setting is a picture's: it is not among the casual rules, a credit with it earns and is ranked as without, and it
  is remembered per player (`settings.toml`, `display.enemy_bullets`), not per game.
- **Picture only, shown** (`bullets-screen-same-*`): two boards of each game, the same presses from power-on through a
  dense pattern (8,460, 9,240 and 10,620 frames), run-ahead of 2 then 1 on both, one with the marks off, one with them
  on, the look changed every 400 frames, turned off and on again, and the 2-frame look ahead: the work RAM, the picture
  and the sound the same at every frame, the whole work RAM, video RAM and picture the same at the end, and the states
  the same byte for byte, but for this: **a save state holds bytes that are not the machine's**, the padding inside
  structs written whole and left as the heap had it when the Machine was made: 2 bytes inside `Sh7709sOnChip::Tmu`
  after `tocr` and `tstr` (`w.pod(tmu_)`; found by decoding two states), and 4 bytes about 220 into the CPU's part
  (GUESS: padding in `Sh3`'s `s_`, not decoded). Two boards that compute the same can differ there: seen in all three
  games, from run to run, 0 to 4 bytes; one run with both boards unmarked had none, but the bytes are padding whatever
  the marks do. A state loaded copies them back. The self-test lets at most 16 such bytes differ, and then runs the
  machine on 300 frames from each state and asks for the same frames. A runner task could zero the padding
  (value-initialise those structs, or write their fields one by one).
- **The colours** (`bullet_view.h`: `kOutlineColour` 0xa0ff00, `kColourColour` 0x8000ff at 210 of 255,
  `kColourStrength`). Measured over the three credits above (`bullets-screen-colours`, every other frame): the ground
  round every bullet marked (a ring 2 to 4 pixels out from its box, in no bullet's box: 11.9 million pixels of every
  stage the credits reach) and the bullets' own opaque pixels as drawn (8.3 million), in histograms of 4 bits a channel,
  **each game judged alone** and the three together. Two colours are near when their CIE 1976 distance in Lab is under
  20. Each vision: plain, and protanopia, deuteranopia and tritanopia at full strength (Machado, Oliveira and Fernandes
  2009, on linear RGB). The bars, for each game in every vision: of the ground, at most 3% near the outline or near a
  bullet coloured; of the bullets, at most 5% near the outline; the colour moves the bullets 30 at least on average,
  and moves at most a third of their pixels less than 20 ("barely", so a game's own bullets of a colour near the tint
  still change); the two looks' colours 40 apart at least. Violet 0x8000ff at 210 of 255 (how far the colour moves a
  bullet on average / the share it barely moves):

  | | plain | protanopia | deuteranopia | tritanopia |
  |---|---|---|---|---|
  | Ibara | 69.1 / 12.6% | 53.2 / 22.2% | 56.5 / 9.3% | 37.0 / 19.8% |
  | Black Label | 70.9 / 1.3% | 54.2 / 13.7% | 59.2 / 5.5% | 42.4 / 8.9% |
  | Pink Sweets | 70.1 / 6.8% | 50.8 / 20.1% | 53.5 / 28.9% | 40.0 / 31.7% |

  The ground near a bullet coloured: at most 0.2% in any game and vision; the outline and the colour 69.1 apart at the
  least (tritanopia); the bullets near the outline at most 3.2% (Ibara, tritanopia). Ruled out
  (`ROSEGARDEN_BULLETS_COLOURS=1` writes the histograms, `bullets-colours-<game>.bin`): the first colour, magenta
  (0xff00ff at 185): pooled it passed, but alone Black Label under deuteranopia moved 30.0, and it barely moved 46.9% of
  Ibara's bullets under protanopia (its purple spears) and 32.6% of Black Label's in plain sight; a yellow outline
  (0xffff00: under tritanopia near 11.4% of the ground and 13.1% of the bullets); white, orange, red, cyan and
  yellowish colours (near the ground or the lime); bluer violets (barely shares as high). Looked at
  (`bullets-screen-looks.png`): Outline keeps every bullet's shape, each ringed; Colour turns Ibara's purple spears and
  blue bullets clearly violet, and a dense burst of Pink Sweets into one violet mass (the tint covers the bullets'
  shading): for counting bullets in a burst Outline reads better.
- **The row's picture** (`BulletStill`, 120 x 40 game pixels, upright, each look). Taken in play at most once a second
  where the marks are densest (4 bullets at least; one with fewer replaces it after 30 s), or under the pause menu
  from the marks shown or from 2 frames run ahead; kept between starts in `{data}/<game>/cache/bullet-still.bin` (its version tied to the colours).
  Its left edge is set by the widest of the three values, so it stays put as the value changes (x 574 in all three
  looks in the self-test's pictures; anchored to the value shown it slid about 80 px).
  Until a game has drawn a bullet the row shows drawn discs captioned "Example" (`sample_bullet_still`). The close-up on
  the Display page centres on the still's bullets when the still is of the frame shown.
- **Cost**: the finder 11 to 46 us a frame on average on the Mac (12, 11 and 21 us over the stretches with three
  boards; 16, 16 and 34 us beside five other boards and the program), the marks 40 to 72 us a frame drawn (the self-test's
  play, all looks); a frame with 500 bullets: outline 0.8 to 1.7 ms, tint 0.25 to 0.57 ms (busy Mac; this PC 0.52 to
  0.91 and 0.27 to 0.45 ms); its single worst frame, 0.1 to 10 ms from run to run, is the machine's scheduling, not the
  finder. **Off costs nothing**: no draw is logged (the blitter's `if (draw_log_)`), no finder runs, no copy of the
  picture is made (`BulletView::before_frame` returns at once; `update_picture` tests one flag). The outline is the
  shape's opaque pixels widened across, then down (twice as fast as looking round each pixel), and never paints a
  bullet's own pixels: every bullet's shape is laid on the screen first, so a dense burst stays bullets, each ringed.
  The video RAM is only read (its CRC is the same after).
- **The self-test**: `bullets` (the machine alone, the three games side by side, about 30 s) plays the credit from
  power-on and holds frames 2000-10000 (Ibara, Black Label) and 2000-11000 (Pink Sweets) to today's counts
  (`bullets-ibara`, `-blk`, `-pink`: 91,291, 54,400 and 129,452 bullets, none missed, none unmarked past 2 lists, 4, 4
  and 3 lists of 7,974, 7,992 and 8,999 wrongly taken, at most), then forgets as a state loaded would; `bullets-marks` draws each
  look over a picture of each game. `bullets-screen` (about a minute): the two boards a game above, the looks in a dense
  pattern (`bullets-screen-looks`), the colours (`bullets-screen-colours`), then a start of the program: play with
  Outline (marked only round the bullets, the native screenshot's picture plain, the credit plain), and the row from
  the title menu (the sample) and under the pause menu, each look, in English and Japanese, then turned on under the
  pause menu after play with it off (`bullets-screen-row-en`, `-ja`).

## Seeking in a replay (the `replay-seek` task, 2026-12-23)

`app/src/replay_seek.*`, the engine only (no screen yet). Measured on the owner's Mac (Apple Silicon, Apple Clang
release build) while it was heavily loaded by other work: the same run's times varied up to four times from one run to
the next, so read the times below as upper bounds, not as what an idle PC does.

- **A state** (`Machine::save_state`) is 41–47 MB: work RAM rle 2.5–4.8 MB, VRAM rle 36–42 MB, the picture and the
  drawn picture about 0.3 MB each. Between two states 120 frames apart (a credit in play, the three games): 38–68 of
  work RAM's 4 KB pages differ (13–52 KB of bytes, about 50 KB compressed); 500–880 of VRAM's (0.6–0.96 MB of bytes,
  390–950 KB compressed plain, 350–690 KB as an XOR against the state before); all 75 of the drawn picture's (about
  130 KB compressed). So nearly all of what changes is VRAM, and a state is mostly the one before it.
- **Kept as pieces**: a state is cut where its contents say (a gear rolling hash, a cut where its low 11 bits are zero,
  pieces 1–16 KB, about 3 KB on average), and each piece kept once (two 64-bit hashes) and deflated (miniz, level 1,
  one compressor reused). New per state 120 frames on: with 8 KB pieces 5.8 MB raw, 2.1 MB deflated; with 3 KB pieces
  3.6–4.0 MB raw, 1.4–1.6 MB deflated; with 1.5 KB pieces 2.8–3.0 MB raw, 1.1–1.3 MB, but gathering that many pieces
  for a seek took up to 0.48 s. 3 KB it is: about 11 KB a frame at full density (a state every 120 frames), so the
  default budget of 256 MB holds about six minutes of a credit before it thins. An XOR against the state before would
  be smaller still, but makes a state depend on the chain before it (thinning and seeking get dearer); not done.
- **Thinning**: past the budget the state that matters least goes, by a priority: a state on a multiple of 120 × 2^n
  has priority n (so the grid's spacing doubles, every other one at a time); those up to 600 frames before a moment
  that gets a state of its own (the credit, a stage, a boss's coming and end, game over, continue, the end), or 120
  frames before a life lost, a bomb or an extend, three more (eight times as dense there); a moment's own state 7.
  (Changed since, see "A reviewer's findings" below: a moment's own state and the last state before it now outrank
  every level of the grid, and the step's budget is 96 MB.) Of equal priority, the one leaving the smallest gap goes; power-on and the last 600 frames (a moment may still come)
  never do. Measured with a budget of 64 MB (the self-test's thin step): Ibara, 13842 frames, 132 states made, 35
  kept (62.5 MB), the grid at 7680 frames, the widest gap 1479, the state before each of its 16 moments at most 960
  frames back; Black Label, 10105 frames, 33 of 94 (63.2 MB), the grid 3840, widest gap 1680; Pink Sweets, 14095
  frames, 26 of 131 (63.8 MB), the grid 15360, widest gap 1934, every moment's own state still there. At the default
  256 MB none of the three credits thinned (132, 94, 131 states, 138–214 MB). An earlier rule (doubling the spacing and
  protecting a window before each moment outright) failed at 64 MB on Pink Sweets: its protected windows alone were
  over the budget, so the spacing ran to 15360 and the moments' own states went too.
- **A seek**: the nearest state at or before the frame is copied out under the lock (compressed), put together outside
  it, loaded (0.07–0.14 s with the unpack), and the board plays on to the frame, keeping its own engine. Playing on with
  the recompiler is twice the interpreter's speed even straight after a load forgets all its blocks: 1.78 ms a frame
  against 3.59 (the same 505 frames, A/B in one run). The first ~100 frames after a load are dearer (blocks to compile
  again), most on a loaded machine (load average 32–45): there, of 50 places a game, the seeks took 0.75–1.41 s on
  average and 1.30–1.46 s of the thread's CPU at most (Ibara's worst: 0.30 s putting the state together, 0.13 s
  loading, 0.93 s for 114 frames on), against 0.1–0.4 s in an earlier run on a quieter Mac. A frame is exactly the
  straight playback's (work RAM, picture, sound) from there on, in every place tried (150 a run, three runs).
- **Frames are not all alike to play**: a seek from power-on into Pink Sweets' start-up failed its limit (frame 88:
  1.53 s of CPU). Measured (a whole seek's thread CPU in s, the load's 0.1–0.2 s with it, loaded Mac, recompiler then
  interpreter): Pink Sweets from power-on to frame 30 0.87 / 0.99, to 60 1.36 / 1.54, to 88 1.40 / 1.64, to 119
  1.41 / 1.87, while 100 frames of play further on took 0.47–1.07 / 0.45–1.08; Black Label to 30 0.14 / 0.20, to 60
  0.20 / 0.45, to 88 0.79 / 1.32, to 119 1.34 / 2.18, and 100 frames of play 0.71–1.34 / 0.84–1.51. So some 30–60
  frames of a start-up cost as much as 100 of play, on either engine, so it is not the recompiler translating (the
  interpreter is no cheaper); a guess, not looked into: the game runs flat out there, with no wait for the next
  frame. Mid-play the interpreter is no better than the recompiler. Hence `Options::dear`: the worker also keeps a
  state when its thread's CPU since the last state passes 0.25 s or half again what `every` frames cost last,
  whichever is more; such states are off the grid (thinned as those before a moment are, since the change below).
  With it the worker kept 9, 5 and 7
  such states (Ibara, Black Label, Pink Sweets), and seeks to frames 30 and 90 took 0.16, 0.69 and 0.34 s of CPU at
  most, against 1.4 s before; the groups then took 191–241 s on the loaded Mac.
- **Long credits** (estimated, not measured: no replay that long was played here): a whole credit (some 25 minutes,
  90000 frames) at full density (a state every 60 frames, about 23 KB a frame) would take about 2 GB. The default
  budget is now a quarter of the PC's memory, 512 MB to 4 GB, so it stays unthinned on a PC with 8 GB or more; past
  the budget the grid away from the moments doubles, and a seek far from a moment plays up to that many frames.
- **The worker** plays a credit at about 62–113 frames a second on the loaded Mac (not measured idle), on its own
  board, at `SDL_THREAD_PRIORITY_LOW`; 26–41% of its time goes to keeping states (`save_state` itself 11–17%, the rest
  cutting, hashing and deflating). It never holds the lock while it plays, only to add a state, thin, or add moments,
  so a seek does not slow it. Closing it (`close()` or the end of the ReplaySeek) stops it between two frames: 0.00–0.07
  s measured, and every state goes with it.
- **Moments** are read from the gadgets' addresses (`gadget_memory`) through an `AchTracker` and a `BossWatch` fed as
  `Gadgets::after_frame` feeds it: credit (the stage counter from below 2 to 2), stage (the counter up one), boss and
  its end (beaten or gone, from BossWatch's states), life lost (player 1's state to 0xE0 while playing), bomb (bombs or
  pieces down, or a full Pink shield spent), extend (lives up one), game over, continue, the credit's end and the
  replay's end. A credit of the self-test's presses has 20–40 of them.
- **The moments file**: once the worker has played the whole replay it writes `<replay>.moments` beside it (text, a
  head line with the rules' version, the replay's frame count, then a moment a line), only when it differs, through a
  temporary file. A replay opened again has its moments at once from it; a file whose head, frame count or order is
  wrong is ignored. `delete_replay` deletes it too. No state is ever written to disk.
- **Replays from 0.1.0 on**: the replay format has not changed since 0.1.0 (`cpu_timing` was already in it; a replay
  without it plays in the interpreter's timing, as `load_replay` reads it), so they seek as they play.
- **The self-test**: `replay-seek`, `replay-seek-blk`, `replay-seek-pink` (one group a game): a credit recorded with the
  achievements' presses and continues to three seconds after the first boss's end, fifty places against the recording
  frame by frame, the moments against the game's memory both ways, the close, and a 64 MB seeker's thinning. Each
  took 343–425 s on the loaded Mac, the three side by side at a load average of 37–57 (recording 65–131 s, the worker
  133–185 s after it, the seeks the rest); the quieter run's recording was four times faster, so about 100 s each on
  a free PC. The seek's limit is the larger of 0.5 s and 400 of the recording's frames of the thread's CPU, so a loaded
  PC does not fail it.
- **Seeks too slow in the whole self-test on Windows, and the fix** (2026-12-23): in the gate's run of every group
  at once on the Windows PC (MSVC), 5, 6 and 12 of the 50 places of Ibara, Black Label and Pink Sweets went over
  their limit (1.14, 1.26 and 0.71 s of the thread's CPU): their seeks took 0.77–1.69 s of CPU, of it 0.22–0.35 s
  putting the state together, 0.12–0.17 s loading it, and the rest playing 93–112 frames on, at 7–12.5 ms a frame
  against 1.8–3.1 ms a frame of the recording. The recompiler forgets every block on a load (runner/recomp,
  `MachineEngine::state_loaded`) and then translates at most 3 ms a frame, running the rest on the interpreter, so the
  first hundred frames after a load cost four to six times those of play (about four times on the Mac). Two changes,
  both in `replay_seek.*`: (1) `seek` keeps the state it put together last, and of the next one inflates only the
  pieces that one did not have, copying the others from it (a piece is known by its two hashes); putting a state
  together then took 0.001 s for a state near the last and 0.05–0.21 s for one far from it, against 0.2–0.58 s before
  (it holds two states, about 90 MB, while a replay is open). (2) A state every 60 frames, not 120, so a seek plays at
  most 59 frames on; that keeps about 23 KB a frame (1.3–1.4 MB new in each state), so the default budget went from
  256 to 512 MB (at 256 MB Pink Sweets' 13,572-frame credit thinned to every 480 frames and its seeks went over again).
  A state kept for dear frames now stands as one before a moment when thinning (it was the first to go, and seeks
  into Pink Sweets' start-up went from 0.17 to 0.84 s of CPU once it had). Measured on the Mac with the three groups
  side by side (Apple Clang, a quieter hour): every place exact, the slowest seek 0.39, 0.43 and 0.38 s of CPU
  (allowed 0.66, 0.68 and 0.50), 0.17–0.20 s on average; states 314, 251 and 359 MB, none thinned; the worker 230–276
  frames a second, 51–65% of it keeping states; the groups 102, 87 and 83 s. Not tried on Windows here.
- **The engine for the frames after a load differs by system** (2026-12-23): with the two changes above, the gate's
  next run on Windows passed Ibara and Black Label (slowest seek 1.00 and 1.14 s of CPU, allowed 1.09 and 1.20) and
  failed Pink Sweets in 3 places (0.70–0.83 s, allowed 0.69). There the frames after a load cost 20, 17.6 and 12.4 ms
  each on the recompiler (0.79 s for 39 frames, 0.95 s for 54, 0.72 s for 58), while the same run's `engine-same` had
  the interpreter at 126–131 frames a second (under 8 ms a frame) and the warm recompiler at 288–306. So on Windows a
  recompiler starting afresh is slower than the interpreter; translating must cost much more there (a guess, not looked
  into: making each block's code memory executable). On the Mac it is the other way: a seek playing its frames on the
  interpreter took 6.4–7.0 ms a frame for Ibara and Black Label against 3.5–4.0 ms on a fresh recompiler (2.7–3.0 for
  Pink Sweets, alike), and the slowest seeks got slower (0.74 s against 0.39). Hence the worker's trials
  (`Options::interpret_after_load`): from a state at frame 300, and every 1200 frames after, it plays 30 frames on the
  interpreter and 30 on a recompiler made afresh, its thread's CPU in `run_frame` alone counted, and `seek` plays its
  frames on whichever has cost less a frame so far (on the recompiler until both are known), then gives the board a
  fresh recompiler back. On the Mac (three groups side by side): trials 6.61 / 4.76 ms (Ibara), 6.78 / 5.09 (Black
  Label), 2.80 / 2.81 (Pink Sweets, 34 of 50 seeks on the interpreter); every place exact; slowest seeks 0.46, 0.59
  and 0.52 s of CPU (allowed 0.95, 0.95 and 0.57: Pink Sweets' slowest was a far jump, 0.28 s of it putting a state
  together with little shared with the last); the groups 121, 111 and 116 s. Whether the trials choose the interpreter
  on Windows and Linux is for their runs to show: the `replay-seek` steps' notes give both measurements and how many
  seeks used the interpreter.
- **A reviewer's findings, and what changed** (2026-12-23): (1) Seeks took seconds on a thinned store: the thin
  step's random places on a 96 MB store took up to 3.0, 2.5 and 8.0 s of CPU (Ibara, Black Label, Pink Sweets; widest
  gaps 1440, 960, 1920 frames). A kept state adds about 1.3 MB of its own whatever the spacing (60 or 120 frames
  apart alike; mostly video RAM, where the game draws its picture, and the two pictures in the state), and the
  frames after a load cost 3–8 ms each, so on a fixed memory budget the two cannot both hold for a long credit;
  making the state smaller or the frames after a load cheaper would mean changing the runner. So the default budget
  is now a quarter of the PC's memory, at least 512 MB and at most 4 GB (`ReplaySeek::default_budget`, from
  `SDL_GetSystemRAM`): 25 minutes of a credit unthinned on a PC with 8 GB, 50 on one with 16 GB or more. Also, a
  moment's own state and the last before it now go only once every state of the grid has, so a seek to a moment or
  just before it stays cheap however thin the rest is. The `replay-seek` step's limit is now never more than 0.9 s
  (it had been up to 1.16 s on the loaded Windows PC). (2) A seek to frame 0 before the worker had kept its power-on
  state was refused as if the replay were closed; it now answers "not yet". (3) The thin step no longer waives its
  checks once the grid is wide: at 96 MB every moment worth a state has its own, and the last state before each is at
  most 60 frames back (55, 58 and 60 measured). Seeks to each moment and to the frame before it were exact and took
  at most 0.51, 0.58 and 0.37 s of CPU. Measured on the loaded Mac, the three groups side by side (the recording at
  2.4–4.3 ms a frame): the 50 places' slowest seeks were 0.68, 0.74 and 0.61 s of CPU against 0.9 allowed; the
  default budget here was 4096 MB, nothing thinned; the groups took 205, 162 and 156 s.
- **The limit measured at the seek, not at the recording** (2026-12-23): in the gate's run of every group on the
  Windows PC, Pink Sweets failed one place of 50 (frame 2458: 0.52 s of the thread's CPU, 0.50 allowed) while every
  frame was exact. Its recording, made before the other groups crowded the PC, took 1.14 ms a frame, so the limit was
  the floor of 0.5 s; the seeks, later, played their frames on the interpreter at about 9.6 ms each (0.559 s for 58),
  against 2.69 ms in the worker's trial. The load of the moment, not the seek's design: a PC with two threads to a core
  makes each thread's CPU dearer. So each seek's limit now also takes 400 of the compared frames that follow it
  on the same thread (their last two thirds; the first make the fresh recompiler's blocks), still at least 0.5 s and
  never more than 0.9 s; a place with too few after it (the end) takes the last such measure. The thin step's seeks to
  the moments compare 30 frames after each and are held the same way.
- **Not modelled reads**: while these groups ran, stderr showed "a read at 004671D9 is not modelled" (and 125B27xx)
  lines; every seek was exact all the same. Not looked into here.
## The gadgets' own screen (the `gadget-screen` task, 2026-12-23)

- **What it is.** Settings > Gadgets > Gadget screen (the page's last row, there with two or more screens or one
  remembered): "With the game" (default) or another connected screen, named as the Display page's Screen row names it.
  settings.toml keeps it as `[gadgets] screen = "with_game"` or `"chosen"` with `screen_name`, `screen_width`,
  `screen_height`, `screen_x`, `screen_y` (and `screen_same_name`), found again by `find_screen` exactly as the game's
  screen is. The row's choices leave out the screen the game is on; a remembered screen that is not connected, or one the
  game is now on (Automatic put it there), leaves the gadgets beside the game with the choice kept. Choosing that screen
  on the Display page for the game sets the gadgets back to With the game. The row takes effect at once and asks
  nothing: the game's window does not move.
- **The window** (`app/src/gadget_screen.cpp`): `SDL_WINDOW_BORDERLESS | SDL_WINDOW_UTILITY | SDL_WINDOW_NOT_FOCUSABLE`
  (and `SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN` false), placed on the screen's bounds as a plain window rather than
  full screen (no full-screen space on a Mac, nothing minimised on a focus change), shown with
  `SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN` 0, and closed before the game's renderer in `~App`. It has its own renderer
  with vsync 0, its own `Text` and `ArtTextures` made from the same `ArtSet` the game's renderer uses. Its events
  (mouse, window) are dropped in `pump_events`; a close asked of it does not quit. Before a ROM set (the message
  screens) it is closed. Not seen, because no window may be shown on this PC: that Windows keeps it off the task bar and
  never activates it, and where a Wayland compositor (which lets no program place a window) puts it. The flags are
  SDL's own for exactly that.
- **When it is drawn** (`App::update_gadget_screen`, once a loop after the game's `present`): only when the text key of
  everything it shows (`Gadgets::shown_key`: speed, inputs, each play reading, rank history, boss, pace) or the scene
  changed, and in play at most once a board frame; a setting, the language, the art, a screen event or its own window
  event marks it to be drawn again. Measured in the self-test: 120 draws in 120 board frames in play, none in 30 loops
  paused, none in 40 loops on the title menu. Once, with five groups of the self-test running side by side, Ibara's
  title menu drew it once more in its 40 loops and never again; it did not come back in runs alone. NOT VERIFIED what
  marked it (the run's log is not kept): GUESS an event from outside the program, a real screen's, which marks it to
  be drawn again. The step now says what changed when that happens (what it shows, or a mark from outside) and asks
  for 40 more loops with no draw at all, so a dashboard that keeps drawing still fails.
- **The dashboard** (`plan_dashboard`, gadgets.cpp): every gadget switched on (sides ignored), in order, split into
  the number of columns that lets them be largest (each column a run of them, the tallest column as short as can be),
  scaled to fit the screen less 6% of its shorter side all round, at most twice their size beside the game. 1920 x 1080
  with Ibara's eight: 3 columns at 1.35; 1080 x 1920: 2 columns at 1.10 (each game the same). The input display's room
  for a second player counts for the scale only, so no gap stands under it. The ground is the title's sky at the
  whole-number scale that covers the screen under the menus' night; in the menus (not paused) only that and the logo,
  no word.
- **Frame times** (this Mac, Apple M-series, the `gadget-screen` step: Ibara in play at the board's rate, 300 board
  frames each, the dashboard drawn into a real hidden 1920 x 1080 window on its own renderer; hidden windows have no
  refresh of their own, so "a screen of another refresh rate" could only be the made-up 144 Hz one, which a hidden
  window does not follow; the game's hidden window with vsync on paces at 60 Hz here):

  | the game's renderer | dashboard | board frame to frame: mean / 99% / most | the dashboard's draw + present |
  |---|---|---|---|
  | vsync off | none | 17.16 / 26.28 / 149.19 ms (one stall at the switch) | |
  | vsync off | on | 16.70 / 25.57 / 25.99 ms | 1.14 / 2.72 / 7.47 ms |
  | vsync on | none | 16.78 / 16.76 / 33.33 ms | |
  | vsync on | on | 16.83 / 33.46 / 33.68 ms | 1.03 / 1.46 / 1.54 ms |

  A second run, the same four cases: 16.72 / 25.15 / 25.99; 16.70 / 25.46 / 26.57 (drawing 1.02 / 2.60 / 3.33);
  16.72 / 16.69 / 33.33; 16.76 / 17.51 / 33.76 ms (drawing 0.88 / 1.43 / 1.68). The board's rate holds with it (the
  mean within 0.1 ms; 60.024 Hz is 16.66 ms). With vsync on, the 99% line moved between runs (33.46 in the first,
  17.51 in the second): a frame now and then falls to the next vsync with and without the dashboard alike (33.33 ms
  most without it). Its present never waited (most 7.5 ms including drawing). The same step reports its numbers on
  Windows and Linux in the gate's report; they were not run here.
- **The self-test** `gadget-screen` (its own group, after `blk` and `pink`; about 100 s here): two made-up screens,
  a start of each game, pictures `gadget-screen-<game>-{menu,wide-en,wide-ja,upright-en,upright-ja,game,back}.png` and
  Ibara's `-row-*` and `-page-*`; each panel's words on the dashboard against the gadgets' beside the game for the same
  paused moment with a boss and a score pace shown (`show_for_test`), the same in all three games.

## The museum's screen (the `museum-screen` task, 2026-12-23)

`app/src/ui_museum.cpp` (the page), `app/src/app_museum.cpp` (the catalogue, the sound), `app/src/museum_view.h` (what
the page is given), group `museum-screen`. The engine (`museum.*`) is used as it is.

- **The title menu** has nine entries now: Museum sits after Records (Play, Practice, Replays, Settings, Controls,
  Records, Museum, Games, Quit), so the steps that choose Records by its index (5) did not change; those that choose
  Games and Quit by index moved to 7 and 8. Nine rows of 80 did not fit above the keys at 1080, so a row is 72 and
  the list starts a little higher (326 of 1080) and may come to 96 above the foot. The band keeps its depth: it stands
  2 inside its row instead of 6 (`kTitleBandInset`; only the selected row has one), so the chrome letters stay at
  three times with 4 px clear above the capitals and below the tails (`type-descenders` measures that geometry; with
  72 and 6 it found 0 and 0). The entry is locked, with "This game has no museum yet.", for a game with no
  recipe; whether it has one is known before the first visit (`museum_tick`), not only once the job has run.
- **The first visit**: the job starts when the page opens. A job reading the cache goes from none of its frames done
  to all of them at once (Pink Sweets' cache took 0.50 s to read on the Windows gate, 0.02 s on the Mac); a job
  making counts its frames up. So once some but not all are counted (or 2 s of real time have passed without the
  cache read) it is making, and the sounds alone are read on a thread of their own (`museum_sounds`, a few seconds), so the music
  room works long before the pictures are made; the catalogue's sounds, when they come, are the same list in the same
  order, so a piece playing goes on. The share the job reports goes on the panel as a bar and a figure. Play begun
  (a credit, a replay) while it is still making stops the job (its runs would take the game's computer, its textures
  be made mid-play); the museum opened again begins it again from the start (`MuseumJob` cannot take up a run where
  it stopped), the sounds read before kept. The sounds' read itself has no way to stop and finishes on its own (a few
  seconds). Self-test group `museum-screen-play`.
- **Sound**: each piece plays on a `PhrasePlayer` of its own, from power-on, fed to a stream of its own (S16 mono at
  16,000 a second, SDL converting) about 0.3 s ahead of the device. Its level is the game's own level in play (the
  master volume squared, the amplifier, the game's volume squared), so a piece sounds as loud here as in a credit.
  Loop is the chip's loop bit at key-on. Turned to once while it plays, it stops at the end of the pass under way;
  turned to loop after it was keyed on once, it starts again (a fresh chip) where it ends. It stops when the page is
  left; it goes on between the two rooms.
- **Pictures** are drawn at a whole-number scale only: by default the largest that fits the stage, up to 8 times (at
  1080; scaled with the screen), and Up and Down step it from 1 to the largest the whole screen holds (a picture
  larger than its stage is centred on the screen). An animation's frame is `floor(t * 60.024 / ticks) mod frames`,
  the board's own rate. The strip's thumbnails are whole multiples or whole divisions of the picture's size. The
  interface (header, words, strip, keys) fades after 3.5 s without input; any input brings it back, Confirm puts it
  away at once and Back brings it back before it leaves the page.
- **The self-test** (`museum-screen`, Ibara made on its first visit; `museum-screen-blk` and `museum-screen-pink`, a
  start each, from the caches `museum-blk` and `museum-pink` leave in `museum-selftest/<id>/cache`, so they need
  those groups; one group of the three starts took 172 s here, so they are apart): every picture opened by keys and again by the pad, each against the catalogue read from the cache by the test
  itself (its pixels sampled at the middle of each block, at the place and scale the page reports); every sound
  opened, selected with one of keys and pad and played with the other, the first 4,800 samples given to the device
  against a fresh `PhrasePlayer` of the same phrase; the mouse (Ibara alone, the page being the same for each game)
  through `Ui::hit_rect`, the targets where the last draw put them. Each group took 40 to 80 s here, 10 to 36 s on
  the Windows gate. The self-test's loop goes as fast as it can and its menu time counts loops, but the job, the disk
  and the sound device go in real time: the checks on those measure real time (the music heard while the pictures are
  turned against the seconds gone; how far the making is, kept through the whole making, not only until the music
  comes; the panel's Listen pressed only while the panel is there). Pictures: `museum-screen[-blk|-pink]-pictures.png` (a sheet),
  `-layout-<room>-<width>-<lang>.png`, `-making.png`, `-zoom.png`, `-alone.png`.
- **Kept away from `clip-pace`**: `museum-screen` and `museum-screen-play` each make Ibara's catalogue from nothing,
  on a thread for each of its runs, all flat out (`MuseumJob`, which this task uses as it is and so cannot lower).
  Started right after `base`, they ran in the gate's first minute next to `clip`. `clip-pace` times a board, four
  frames a tick, beside a clip and wants at least 85% of the frames a second it kept alone. In one gate run on Windows
  it kept 190.0 of 224.5 (84.6%) and failed. A run before had passed, and here on the Mac `clip` beside
  `museum-screen` passes (212 of 215, a load of 9.6). Both groups now need `clip`, so they start once it is done. That
  costs the gate nothing: `clip` (about 55 s) plus `museum-screen` (about 150 s) stays well inside `rank-story` (about
  320 s). The cost is that if `clip` fails, these two are not run.
## The replay board (the `board-client` task, 2026-12-23)

The program's side of the shared-replay board (`app/src/board.*`, no screen yet) and the windowless check its scores
rest on (`app/src/replay_check.*`). Found and measured on the Mac (Apple Clang, the recompiler, the cache timing);
WinHTTP's half of the shared request (`app/src/http.cpp`) is compiled only on Windows and was not run here.

- **One home for the program's requests.** `http.h`: WinHTTP on Windows, libcurl loaded at run time elsewhere, the
  same libraries, option numbers and system names the update check used. The update check now asks through it with
  its old terms (redirects followed, 5 s to connect, 8 s a receive on WinHTTP, 15 s in all on libcurl, at most a
  megabyte). One change: an answer over the megabyte now counts as no answer on WinHTTP too (it used to be cut and
  read). The board's requests follow no redirect (WinHTTP's redirect policy *never*, libcurl's FOLLOWLOCATION off),
  send no cookie (WinHTTP's cookies disabled; libcurl's cookie engine is never started), take only http and https
  (libcurl's PROTOCOLS_STR, or PROTOCOLS on a libcurl older than 7.85), and send `Expect:` empty so a share is one
  round trip. An answer's size is checked before it is stored, a cancel is seen by libcurl's progress callback and
  between WinHTTP's reads (a WinHTTP request blocked in its send cannot be stopped; its job is answered *cancelled* at
  once and the thread ends on its own time limit).
- **Addresses.** `https://` with a host of letters, digits, dots and dashes, an optional port, a path; no user name or
  fragment. A query only after the path and only of letters, digits and `= & _ . - ~` (the lists' `?page=N`); the
  board's own address (board.json's or `ROSEGARDEN_BOARD`) takes none, as the paths go after it. Plain `http://` only to `127.0.0.1` with a port named, and only from `ROSEGARDEN_BOARD`, never
  from board.json. board.json is read with no redirect followed, at most 8 KiB; `format` above 1 is told as *needs a
  newer Rose Garden*. Its message: whole code points, control characters, line separators and the bidirectional
  overrides (U+202A-U+202E, U+2066-U+2069) each made a space, cut to 200 code points.
- **Limits on what a stranger sends.** Answers: a run's at most its replay's largest base64 (349,528 bytes) and 8 KiB
  more; a page 64 KiB; anything else 8 KiB. A replay: base64 checked for length before it is decoded, the deflated
  bytes at most 256 KiB, unpacked by tinfl into a 32 KiB window and refused as soon as the text passes 4 MiB (64 MiB
  of one letter, 65,200 bytes deflated, is refused in about 20 ms having held 4 MiB), the zlib checksum held, nothing
  after the stream. Numbers: whole, score 0 to 99,999,999,999, stage 0 to 99, continues 0 to 9,999, frames to six
  hours; codes exactly as the board writes them; names by the protocol's rule; `shared` a day `YYYY-MM-DD`; state one
  of three; a page at most 20 runs; a game one of the three ids, and the folder named by the program's own table's id.
  A delete key: 1 to 128 of letters, digits, `-` and `_` (so it can never break the header it is sent in).
- **The strict reading** (`strict_replay`): parse_replay, a known game, 1 frame to six hours (1,296,518 at 60.024),
  no control characters but tab and line ends, at most 80,000 presses (4 MiB of the program's own replay text holds
  some 89,000), each let go inside the run (no press still held, frame + hold at most frames + 1), no two presses of
  one button overlapping, at most 4,096 pokes of at most 1,024 bytes, 64 KiB in all, each inside work RAM and inside
  the run, the stage name at most 40 printable ASCII characters, the practice note at most 200 bytes of plain UTF-8,
  the score -1 to 99,999,999,999, the clock's year 2000 to 2099 (the clock chip keeps the year modulo 100). A fetched
  run is written again from what was read (replay_text), never as the board's text.
- **Kept in the data folder.** `{data}/<game>/board/shared.json` (each shared run's code, delete key, name, own replay
  file and time); fetched runs in `{data}/<game>/board/runs/run-YYYYMMDD-HHMMSS.toml` with what the board said beside
  it (`.json`): apart from `replays/`, which is all that list_replays, the records, the best pace and the ghosts read,
  so a stranger's run never counts as the player's. A shared.json that is there but cannot be read (damaged, over 4
  MiB) is never written over, as the delete keys in it are the only way to take those runs off the board: a new share
  first renames it `shared-damaged-<time>.json` beside it and starts a file of its own (and is refused if it cannot
  rename it); removing a run leaves it as it is and says why.
- **What a share sends.** Only once a share is asked for, and only the replay file's contents as the program writes
  them, from what it read of the file, with `recorded` left out: no comment, line or field of the file's that the
  program does not write itself. A 6,000-frame credit's text, 12 KB, sends some 1.9 KB.

### Each game's settings in the EEPROM

Each game's Test Mode (the test switch from the title) has a settings page, DIP SWITCH SETTING: a row a setting, down
moves, right changes, the shot on *save* then Start ("press start to save setting") and Start again ("are you sure?")
writes the EEPROM. Found by changing every row in turn from one machine state on that page and saving, on a fresh chip
(the board self-test does this every run, `board-settings-<game>`); each row changed one byte of the words below and
nothing else. The EEPROM's words as Machine::eeprom gives them (16-bit, the high byte first in each pair below).

- **Ibara.** Test Mode's fifth entry. Rows and the byte each writes: chute type word 6 high (0x00 single); coin 1 word
  0 high, its credits word 0 low; starting coin word 1 high; continue play word 3 high (0x0A *free*); demo sound word 3
  low (1 on); difficulty1 word 4 high, difficulty2 word 4 low (3 and 3, *normal* and *medium*); extend word 5 high,
  player counts word 5 low (3 ships); ranking save word 7 low (0 off). GUESS: word 2 is the second chute's coin (no row of
  a single chute's page writes it); it is kept with the settings all the same. Word 7's high byte reads 1. The factory words 0-7: `0101 0101 0101 0a01 0303 0102 0001 0100`.
  Words 8-15 (`1003 1f0f 0000 0004 0000 0002 0000 8000` on a fresh chip) are written by no setting; then the
  programmer's signature from word 16 ("programmed by S.YAGAWA!?"), `GAME` at words 30-31 and the score table.
- **Ibara Kuro Black Label.** The same page with one difficulty (word 4's high byte; its low byte is written by no
  row): chute type, coin 1 and its credits, starting coin, continue play, demo sound, difficulty, extend, player
  counts, ranking save, each in the same byte as Ibara's; the same factory words 0-7. Words 11-15 are 0.
- **Pink Sweets.** Test Mode's second entry (its menu: game mode, DIP switch setting, screen test, I/O test, sound test,
  initialize ranking, adjust time); the same page as Ibara's, packed into words 0-2 by bits. Each row changed one
  step and saved: chute type word 1 0x1433>0x5433 (bit 14); coin 1 word 0 0x1111>0x2111, its credits
  0x1111>0x1211; starting coin word 1 0x1433>0x2433 (bits 12-13); continue play word 2 0x027a>0x0270 (bits
  0-3, 0xA free); demo sound 0x027a>0x026a (bit 4); difficulty1 word 1 0x1433>0x1443 (bits 4-7), difficulty2
  0x1433>0x1434 (bits 0-3); extend word 2 0x027a>0x0a7a (bit 11); player counts 0x027a>0x037a (bits 8-10);
  ranking save 0x027a>0x02fa (bit 7). The factory words 0-2: `1111 1433 027a`; words 3-7 stay 0xFFFF. Changing
  a difficulty, extend or player counts also wipes word 32 (`Pi`, the start of the score table's `Pink...` mark:
  the table is made again).
- **Factory** (`factory_settings`): a fresh chip (every word 0xFFFF; the game writes its defaults on its first start),
  or those words exactly as the game writes them. A credit played (coin, continues, a score in the table) leaves them
  as they were, so a run from a player's own saved EEPROM is ranked like one from a fresh chip (measured each run:
  `board-check-<game>`, the EEPROM a credit left).

### The check

`RoseGarden --game ZIP --check-replay FILE` (handled in main before anything else: no SDL, no log, no settings, no
data folder; the self-test points `RECOMPLAUNCHER_DATA` at an empty folder and finds it empty after). The replay is read
strictly, played on a board of its own on the recompiler with its own recorded CPU timing, and judged:

- **differs** when the work RAM's or the picture's CRC after the last frame is not the file's, or the score the game
  shows then (find_hud, as the program records it) is not the file's `score`.
- **score** is player 1's score as the game shows it after the last frame. **stage** is the highest stage reached by
  the credit that score belongs to: the last credit begun in the replay (a credit begins as the stage counter goes from
  the ship select to the first stage, as the achievements' tracker counts it); 0 when no credit was played. A run
  that clears the last stage shows that stage (an all-clear is not told apart from reaching it). **continues** is
  the continues taken in that same last credit (the tracker's rule: back in play after the game over, or the score
  starting again lower). So with more than one credit in a replay, the score, stage and continues are all the last
  credit's; the earlier credits count for nothing, which a player can only lose by.
- **ranked**: not Casual, no practice, no pokes, player 1 seen in play and player 2 never, the factory settings in
  the EEPROM it began from, and no press of Test anywhere in the run: Test Mode inside a replay can change and save
  any setting before the credit, or put it back after (the Operator menu presses Test into a recording), so a run that
  presses it is not ranked whatever EEPROM it began or ended with (`board-check-ibara`: the credit's first half
  ranked, the same half with Test pressed in it ok and not).
- **fingerprint**: SHA-256 (the program's own, FIPS 180-4, also release_check's now) over a canonical text: the game,
  the power-on clock and day of the week, the CPU timing, the EEPROM, the length, each poke in order, each press as
  frame, button and hold sorted by frame then button (the strict reading allows no two presses of a button to
  overlap, so the order is the run's), and the end: both CRCs and the score. The time recorded, the stage's name, the
  Casual mark and the practice note are left out: the same run marked otherwise has the same fingerprint (the Casual
  mark is a claim the run itself cannot show). Checked: the file with its head's lines reversed, `=` spaced, hex in
  capitals, its presses in reverse order and comment lines between gives the same fingerprint.
- Measured on the Mac with three games' checks side by side: a 6,000-frame credit in about 50 s per check while the
  other gates ran (the machine shared eight ways).

## The rank's story on screen (the `rank-screen` task, 2026-12-23)

One page for a credit's rank story (`app/src/ui_rank.cpp`, `app_rank.cpp`, `rank_view.*`; `rank_story.*` as it was).
Made and tried on the Mac only (Apple Clang); plain standard C++ and SDL, nothing of the system's.

- **Where it opens.** At a game over (the player out of play with no life left, `RankMarks` below) a quiet plate
  over the game, at the top left with the other marks: "The rank's story / Tab / LB What moved the rank". It never opens
  by itself; Start and a coin play on as always, and the plate goes when the player is back in play, after 60 s, or in
  practice. The key is a new bindable system control, `rank_story` (Tab, the pad's left shoulder), read only while the
  plate shows, so it takes nothing from the game. From the replays page the pad's X / Shift+Enter on a replay, from a
  replay's end page an entry of its own, and from the Records page Shift+Enter (the plain credit kept with the highest
  score: the Records page shows the board's scores, not replays, so that is "the record's" credit). Esc goes back to the
  game where it stood (the board frozen under the page, to the frame) or to the page it came from.
- **What it shows, on the rank gauge's measure** (the gadget's: 0 is the credit's first rank, 100 the hardest the word
  can be, `rank_gauge`/`rank_amount` = (base - raw) / base x 100 with base the credit's `rank_from`). The line from the
  story's samples (every 15 frames, exactly the board's rank) and its moments (before and after each), the creep of a
  sample's interval spread evenly over it; drawn a column a 2 px, each column its highest and lowest, so no peak is lost
  between two (the self-test compares the highest column with the board's highest frame). The axis' top is a round
  number just above the line (5, 10, 20, 25, 40, 50, 75, 100, then by 25 or 50), and below 0 when the rank went easier
  than it began. Stages as grounds with their numbers, bosses as a gold bar from coming to end (a diamond where it came),
  lives lost as crimson dots on the line, the three moments that moved it most numbered on it and listed below
  ("A new stage", "A life lost", "An item taken"...: words per game and direction), each one Enter away in the replay;
  beside it what raised it and what lowered it by cause, largest first, on one scale, in each game's own words (Black
  Label: "Roses left by bombs" lowered it, "Enemies destroyed"; Pink Sweets: "The rose readied and let go", "Items
  taken, options kept", "The ship's speed and formation"). No advice and no grade.
- **The marks** (`RankMarks`, saved as `<replay>.marks` beside the replay and its `.rank`, the text "rank-marks 1"):
  what the rank story does not keep, read from work RAM each frame by the gadgets' own addresses: a life lost (player
  1's state going to 0xE0 in play, as the achievements read it), a game over (from play to 0 with the stage counter in a
  credit), a continue (back in play after one), and the boss (the gadgets' `BossWatch`: came, beaten, or gone). A loaded
  state leaves them not whole, as the story. GUESS: every boss is called "Boss": the watch does not tell a mid-boss from
  a stage's boss, and no table of which is which was looked for.
- **A replay without its story** (made before the rank story, or its files deleted) is told on a worker thread when its
  page is asked for: the replay played on a board of its own (`tell_rank_of_replay`, the engine the settings choose),
  the progress drawn, Esc cancels it; both files are written beside the replay after, so it is told once.
- **A moment in the replay.** Choosing a moment of the credit just played ends that credit (it could still be
  continued), so the first press only says so (a toast, and the key reads "Again: end this credit and watch") and a
  second press on the same moment within five seconds goes on: the credit is kept as a replay (as leaving it would),
  then that replay plays from its start, run on unseen as fast as it goes (500 frames a loop under the self-test, 14 ms
  a loop otherwise) to 3 s (180 frames) before the moment, and shows it from there. Back while it runs on stops the
  replay (the replays page, as at a replay's end): a moment late in a long credit is a long way from power-on.
- **Black Label's "stage" cause** is no stage: its only store of that kind (0x0C06D6FA) is the credit's set-up putting the
  rank back to the easiest as play begins (again), and the page calls it "Put back as play began" there.
- **The self-test**, groups `rank-screen` (Ibara), `rank-screen-blk`, `rank-screen-pink`, side by side, each under a
  minute here and on Windows with two boards at once: each game's long credit (the rank story's scripted credit), short (a coin and Start, nothing pressed, to its end
  or 8000 frames) and empty (two seconds) told one after another on a board of its own on one worker thread while the
  program starts (two at once made the group a few seconds shorter but put a third busy thread in a slot the gate counts
  as one core, beside groups that measure real time), written as replays;
  every page compared with the engine's sums and moments and with work RAM's rank after every frame (each sample exact,
  each stage's hardest frame within one sample's creep, the highest column where the board was highest), pictured wide
  and upright in both languages with every word in its place. Ibara's start plays its short credit in the program
  (fast-forward) for the note, Start playing on, the key, a moment in the replay (the frame and work RAM's rank there
  are the credit's), the replays page, telling again, and the Records page.
- **`clip-pace` on a fast computer** (found by this task's gates, `app/src/clip_selftest.cpp`): the board's pace beside
  the clip is measured one frame a tick for up to 3 s, then four frames a tick until the clip ends. The Mac made Ibara's
  clip in 2.0 s, so the second pace had 0 ticks and the step failed ("beside it 0 of 0 ticks"). Now, when the clip ends
  before both paces have more than 60 ticks, Ibara's clip is made again (the same request at the same low priority, in
  a folder of its own, removed after) for the pace still unmeasured, at most four times; the note says how many. Tried
  here with the first four-frame pace forced to nothing: one clip again, 114 ticks beside it.
