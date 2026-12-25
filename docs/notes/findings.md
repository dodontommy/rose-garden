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

## The program up to 0.2.0

The sections from "The menu's art" to "The recompiler made fast" (2026-12-19 to 2026-12-23) are in
`docs/notes/findings-to-0.2.0.md`, unchanged: look there too, before finding a thing out again.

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
- **`pace-by-clock` and the clips' board in the background** (the `clip-button` task). With the clip button came a
  second board on a low-priority thread of its own beside every credit (`clip_shadow.h`). The gate on the PC, all
  groups side by side, then had `pace-by-clock` at 593 frames in 10 s (the gadget's pace 56.3 at the end). Read on the
  Mac: the self-test runs the board faster than the clock before the step, and the second board, which at its low
  priority goes no faster than about 47 frames a second there, was 4,853 frames behind as the measure began and
  5,320 at its end, flat out on a core of its own throughout; a player's, paced from its first frame, keeps step. The
  step now starts that board again from a state of the player's board (as after a state loaded) and measures once it
  is within 3 frames: 3 behind after 0.06 s, at most 4 during the ten seconds. 597 frames in 10 s on the Mac with it,
  597 with it stopped: in step it costs the player's board nothing seen here. And the `clip-button` groups, which play
  three boards each and make videos at a normal priority (the self-test's), now run after `gadgets`
  (app/selftest-groups.txt), as `museum-screen` waits for `clip`.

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

That still failed two tasks on 2026-12-23 with nothing wrong: beside the clip the board made 190.0 frames a second
four a tick, under 85% of the 224.5 it made alone some seconds before and after, while other builds and self-tests came
and went on the gate's PC. So `clip-pace` takes the board alone, beside a clip of its own (started for the turn and
stopped after it, at the program's low priority) and alone again, in turns of half a second, the alone turns' mean
against the beside turn's; judged by the middle of the turns, three at least, and while that is too slow, more of them,
up to twelve (the conductor's version, 2026-12-23, taken over whole so the trees that have it merge alike: a board held
up 20 ms a tick beside the clip was caught there, 55% and 52% kept).

That alone could not catch the fault the step is there for. On a PC of 16 logical processors a clip whose thread runs
at a normal priority slows the board no more than one at the lowest: each has a processor of its own. The clip's thread
put at `THREAD_PRIORITY_NORMAL` while still reporting itself lowered (so that only the measure could tell): one frame a
tick 99.9% kept, four 99.4%, in twelve turns each; neither did it fail with the process on two processors of two cores
(98-99%), nor four a tick on one processor (85.6 to 93%: this PC's board needs a third of each tick there, and the
clip runs in the rest). So a third kind of turn: the board as fast as it goes (unpaced: a computer so slow the board
needs all of it), the process on one logical processor for each of those turns (`OneProcessor`: Windows
`SetProcessAffinityMask`, the highest processor of a core picked at random for each turn, so two self-tests at once
seldom meet for long (a process's id would not do: Windows gives multiples of four, two of eight cores); Linux the
test's thread, which the clip's threads started after it take on; macOS binds no thread and changes
nothing), turns of a quarter of a second (the board plays through the game's scenes faster, and their work differs:
230 to 1,400 frames a second alone in one run). There a clip that gives way leaves the board its processor, and the
PC's other work cannot come between them either, as the gate runs the group above normal priority. At least 65% kept:

| | as fast as it goes, kept |
|---|---|
| clip at `THREAD_PRIORITY_NORMAL` (the fault), quiet PC | 40.6% (12 turns, 15 to 56% each) |
| the same, 10 processes spinning below normal | 44.9, 45.6, 44.1% (12 turns each) |
| clip at `THREAD_PRIORITY_LOWEST` (as it is), quiet PC | 75.9% |
| the same, 10 processes spinning below normal, three runs | all passed (the last 76.7%; paced 100.3 and 100.6%) |
| as it is, beside turns only while the clip writes (below) | passed: 82.5% (paced 99.8 and 103.3%) |
| the fault, the same | 34.4% (12 turns; paced 98.9 and 98.0%, which would have passed) |

Those first four rows had a fault of their own (found in review): a clip spends its first 0.7 s catching up from its
state before the encoder is given a frame, so a turn of half a second beside a clip just started never had the encoder
at work. Each beside turn now waits (up to 20 s) until its clip is writing, and counts only when the clip was still
writing at its end and the turn ran nine tenths of its length; a turn that does not is reported, not counted (the
clip's failure, if it failed, said), and each kind needs three counted turns.

A clip that gives way still takes some of that processor (76% kept, not 100%): its encoder's own threads (Media
Foundation's) keep a normal priority by design, and a clip's start-up runs there too. Half (a processor shared) is
what the fault gives. On one processor alone the paced turns fail even as it is (one frame a tick, 47 late ticks of
165 beside the clip against 22 of 177 alone: the encoder's thread takes turns with the board when its tick comes), so
those stay on every processor.

Tried and dropped on the way: holding the clip's thread between turns (a hook in `ClipJob`; a clip of its own for each
turn needs none); both turns of a pair from one saved state of the board (a state loaded makes the recompiler's next
frames many times slower, 17 ms of CPU a frame, and that is what the turns measured); "had a processor" as the
thread's CPU time over the turns' time (Windows counts a thread's time in 64ths of a second). Under 16 to 32 processes
spinning at a normal priority (more than the gate's PC has beside its timed groups) an earlier form of these turns
(the clip held between them, six to twenty-four pairs) kept 67 to 84% as fast as it goes with the clip as it is and
failed 2 runs of 10; that load is not tried on this form (other tasks' timed checks share this PC).
The fault (`ClipRequest::background` false, or the thread at a normal priority) is caught by the turns as fast as it
goes alone, and the step also fails at once when the system reports the clip's thread not lowered. clip-disk-full's
and clip-cancel's clips run at a normal priority (`background` false: what they check is not it), and clip-cancel
gives up only after a minute with no progress, not a minute in all.

Seen on the way, not this task's (2026-12-24, the worker's Linux box, 6 cores, GCC 13, libvpx 1.17): `clip-small`
failed twice in two runs of the group, its VP8 clip still 3,973,846 to 3,974,480 bytes after the second try, at about
1.48 Mbit/s, against 3,333,333 asked for. That clip is made before `clip-pace` runs, and nothing above changes it.
`clip-pace` passed both runs: as fast as it goes 65.4 and 69.8% kept, paced 100.0 / 102.5 and 100.0 / 101.1%.
The gate then failed `gadget-screen`'s frame times (17.51 ms a frame without the dashboard, 25.52 with it, on the
gate's PC). They failed here too: alone on the box, 16.67 against 23.89; and with the pair measured again (a change
to `selftest_gadget_screen.cpp` that came into this tree from other work meanwhile, kept as it came), 23.29/115.81,
33.94/173.13, 35.65/70.97 under a heavy load. Neither `clip` nor anything it changes runs in that group's process.
The gate's next run passed `gadget-screen` (16.61 against 16.65 ms) and failed `museum-screen-player` instead: "the
music did NOT move on while the pictures were turned (6.8 s of it given in 18.0 s)", the gate's PC so busy then that
`museum-screen-blk-sounds` took 51.6 s (1.4 s the run before) and `board` 215 s. That check, too, takes one measure
against the clock with no second try; `clip` passed in both runs.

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
- **The music while the pictures are turned, on a full PC** (the `museum-steady` task, 2026-12-24). A gate failed
  `museum-screen-player` with "6.8 s of it given in 18.0 s": the step wanted half the wall clock's time given to the
  device. The museum keeps 0.3 s queued (`MuseumView::kAhead`, topped up once a loop), and the stretch's loops read
  and compare whole pictures. Logged loop by loop: alone here, 708 loops, the longest 0.01 s, the queue never under
  4,428 samples, 0.9 s given in 0.9 s. Beside 12 busy processes (and other workers' gates), one run took 570 s: 39 of
  the 708 loops outlasted the queue, the longest 9.26 s, the queue down to 7 samples, and 39.4 s were given in 79.0 s.
  That passed the old rule by 0.2 s. So the device runs dry inside the test's own long loops. That time can never be
  given, and the program is not at fault: a player's loop draws one frame, not three plus a read-back. The step now
  counts as owed each loop's time up to what the queue holds and wants three quarters of that given, less 0.1 s (in
  that run, 39.4 of 39.5 s owed). Broken on purpose and put back: with `museum_feed` giving nothing in the pictures
  room it failed (0.0 s given, 0.7 owed); fed at 0.6 times its pace there, it failed (0.5 s given, 0.9 owed). On an
  idle PC the stretch can be as short as 0.4 s, and over so short a stretch the 0.3 s queue and the 0.1 s hide a
  crawl (the review found the 0.6x break would pass at 0.5 s owed). So the step stays on the pictures with the music
  on until 2 s are owed, then brings the faded interface back with the mouse for the piece's note. Broken again that
  way (0.6 of each loop's owed time fed, up to the queue): it failed, 1.2 s given of 2.0 owed. Ten
  runs beside 6 busy processes at the test's priority, other gates running: all passed. Two of them ran dry: 5.0 s
  given in 11.0 s, 5.0 owed (the old rule wanted 5.2), with loops of up to 3.7 s; and 5.5 s given in 10.2 s, 5.5
  owed. Each group run took 18 to 263 s. (Those runs came before the 2 s minimum, which changes only stretches with
  less owed.) The other
  limits in seconds in these groups were looked over. `from-cache` wanted the pictures within 2 s of the wall clock;
  it now allows four times the test's own read of the same cache (`read_museum_cache`, through the job's own `load_cache`) just
  after, if that is longer. The player's 10 s waits end a wait early, not the step, except "turned to once, it did NOT
  end" for a sound of 0.23 s. The 60 s and 150 s waits for the making's thread are guards against a hang. The
  five-second and two-second waits on the interface count loops, which a busy PC only lengthens. All left as they
  were.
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
## Whole games (the `whole-games` task, 2026-12-23)

`runner/whole_game/` (its README says how): a credit of each game played from power-on to its ending by a bot on our
machine, kept as a fixed list of inputs and work RAM writes by frame (`GAME.list`), then played by MAME and by our
machine and compared frame by frame.

- **The bot** (`whole-game-bot`, bot.cpp) reads work RAM after each frame and chooses the next frame's buttons: the
  coin, start and ship as `scenarios/coin-start.toml` presses them, then the shot held, the stick across toward the
  enemy worth most that a shot can hit (a boss's core first) and up or down toward the playfield's foot, and in Ibara
  and Black Label a bomb at a boss every 900 frames at most while one is in stock. Decided every 4 frames, so the lists
  are 2,900 to 5,300 runs (23 to 40 KB).
- **The ship's place**, found for the bot (the runner's `--ram` over player 1's block while the stick was held each way,
  a throwaway script): Ibara and Black Label +0x10 up and +0x14 across, Pink Sweets +0x18 and +0x1C, longs in 16.16, up
  from the playfield's foot (66 as a credit starts), across 480 at the middle (Ibara's ship went 370 to 590). The
  enemies' places (+0x24/+0x28, Pink Sweets +0x2C/+0x30; "Bosses") are on the same scale: with the aim offset 0, the
  frames in which the aimed enemy lost health had the ship within 8 of its across, falling off evenly to both sides
  (12,000 frames of Ibara's stage 1, `--aim` and `--aim-offset`). "Across with 512 at the middle" above is wrong by 32.
- **The cheat: player 1's ships in stock written back to the credit's start (2), once a second**, from 60 frames after
  the ship is first in play to the frame the credit ends (one `P` line a list). It disturbs the game least of what
  keeps a credit alive: every hit, explosion, return, rank fall and lost power runs as it would, and the write changes
  nothing while the stock is already 2 (a write lands at most 60 frames after a ship comes back; a credit ends only
  when a ship is lost with none in stock, and a lost ship takes 240 frames or more to come back). Being fixed by frame,
  it keeps the credit alive under any CPU timing, so the same list serves the pace comparison. An extend in between
  would be taken back to 2 (none was seen).
- **How far the bot went** (frames of the list, its log in the list's comments):

  | | Ibara | Black Label | Pink Sweets |
  |---|---|---|---|
  | Frames | 98,149 | 96,599 | 176,967 |
  | Stages begin | 1881, 9629, 21837, 34681, 52445, 69037 | 2111, 8949, 20259, 32102, 46532, 61344 | 1800, 11246, 28888, 53097, 72977, 94126, 147802 |
  | Stage bosses (100,000 cores) | 9041, escaped (21587), 34214, 51907, 65394 + 68548, 87060 | 8361, 19731, 31635, 45994, 58501 + 60855, 77241 | 9974, 27804, 51882, 71852, 92948, 146632, 167649 |
  | Last boss | 300,000 core beaten at 91580 | 300,000 core at 81548; the ending's picture 85117 | second form (slot 28) beaten at 171997 |
  | Credit over | 95149 (stage counter to 0, the title) | 93599 | 173967 (scene byte to 0) |
  | Ships lost (cheat) | 137 by 90,000 | 105 by 90,000 | 224 by 170,000 |

  Each list is played on 3,000 frames past the credit's end. All three reached their endings. Pink Sweets' sixth stage
  is long: 53,700 frames, a run of mid-bosses (50,000 cores beaten at 104568, 120169, 126657, 133283) before its boss;
  the bot's first give-up rule (40,000 frames in a stage) stopped there and was raised to 60,000. The runner noted
  reads that are not modelled from Pink Sweets in that credit (0x004671D8-DF near frame 6500-9974, 0x125B2748-4F before
  11246, 0x0334ADB8-BF near 72000): see below whether MAME agrees.
- **Each list replays the bot's run exactly**: `whole_game.py bot` plays the list on ibara-headless (`--inputs`,
  `--pokes`, the new `--pokes FILE`) and compares every frame's trace line with the bot's own: equal in all three.
- **MAME in pieces.** A whole game takes MAME hours here (traced, 12 to 17 frames a second with the PC busy), longer than
  one command or one session of this task lasted; runs were stopped three times part way. So MAME runs in short
  processes whose results are kept, and a stopped run goes on (README). What that needed, measured:
  - A state saved from the frame-done callback is at the frame boundary: a segment from a state saved at frame 600
    (boot, no buttons) gives work RAM equal to an unbroken run in every frame after.
  - **The first frame's picture after a load is not the run's**: the screen's bitmaps are not in a state, and a frame's
    `fb` hashes the drawing of the frame before. A segment therefore starts two frames early and runs one untraced.
  - **Buttons set from a script before or after a load reach the game only from the frame after the first**: a button
    set from Lua takes effect at MAME's next input update, at the end of a frame, and the inputs are not in a state;
    with the shot held across a boundary, work RAM differed from the first frame after it (frame 3399 of a test). The
    script now sets the buttons, runs one frame from power-on for that update, then loads the state: equal in every
    frame across boundaries with buttons held (3398), changing (1700) and with a poke at the boundary.
  - **After a load MAME writes its sound file at 48 kHz, resampled** (three times the samples, the header still saying
    16 kHz), so the sound is taken from one untraced run from power-on to the end instead.
  - The frames before a segment run untraced, reading only the 8 bytes of the idle-loop speedup that the trace's full
    read of work RAM goes through (its handler can spin the CPU): a segment run so from power-on equalled the runner in
    every frame (frames 1700-4000 of a test).
  - The conductor took MAME's runs off the slots (six of them had held six of eight, and every task's checks waited):
    MAME now runs at idle priority holding no slot.
- **The cache timing plays another game from the same list.** Ibara's list under `--cpu-timing cache` (the recompiler
  engine, `--watch` on the stage counter and player 1's block): stage 2 begins at 13204 (interpreter timing 9629),
  stage 6 at 93916 (69037); the cheat's writes end where the interpreter's credit ended (95149), and at 96265 a ship is
  lost with none in stock, the last boss not beaten. The inputs are fixed by frame, so once the game's own frames fall
  behind the board's (slowdown) the shots and moves land elsewhere and the credit goes its own way; the lists reach
  the endings in the interpreter timing only.
- **Pace against MAME's recompiler** (`compare --pace`, checks/m4.toml's rule), over the lists' first 10,000 frames
  (boot, coin, start and the first stage and its boss), MAME's recompiler traced in pieces as above:
  - Ibara and Black Label keep pace: every picture both show first appears within 4 frames of MAME's, and at least 60%
    of MAME's distinct pictures show.
  - Pink Sweets fails the 60%: 4,905 of MAME's 9,074 distinct pictures show in ours. Of those that show, every one
    first appears 1 frame early to 1 frame late; what is missing is half the pictures in nearly every 500-frame stretch
    (often exactly 250 of 500). Why, below ("Pink Sweets under the cache timing").
- **Pace over the whole lists.** MAME's recompiler is now never started from a state (`whole_game.py`, `DRC_PIECE`:
  pieces of 25,000 frames, each from power-on): a state holds no recompiled code, and a run from one was not shown to
  equal an unbroken run, so the 10,000-frame pieces above (all from power-on) stand and nothing past them was compared
  that way before. A whole-list probe (a throwaway script: the same recording, pokes and flags, the picture's CRC of
  every frame, work RAM not hashed but the 8 speedup bytes read as `trace.lua`'s untraced frames do) gave the same
  picture as the recompiler's full traces in all 73,149 frames of Ibara's pieces 25,001-98,149, at several times their
  speed. Against the cache-timed runner (`--cpu-timing cache`):
  - **Ibara: the same picture in every frame from 2,001 to 18,101, then a frame behind.** At 18,102 ours shows frame
    18,101's picture again (the game did not finish its frame before vblank) where MAME's recompiler moves on; from
    there ours shows each of its pictures a frame late (lag +1 to 18,162 and 18,222-18,437). The inputs being fixed by
    frame, the ship then moves and shoots a frame off and the credit goes another way: no picture after 18,437 is
    shared, and the rule fails over the whole list (17,336 of 94,740 distinct pictures).
  - **Black Label: the same picture in every frame from 2,001 to 29,989, then a frame behind.** From 29,990 ours shows
    MAME's pictures a frame late (the game's pictures alternating there, every other one at lag 0); no picture after
    30,209 is shared. The probe was stopped at frame 49,581 (a session ended); over frames 1-49,581 the rule still
    passes on its count (the first 30,000 frames carry it), but from 30,001 184 of 9,878 pictures show, from 40,001
    none; the rest of the list was not compared.
  - **Pink Sweets** (the probe stopped at frame 169,106): the rule fails over 1-169,106 (14,623 of 166,560); half the
    pictures shown to frame 30,000 (lags -2 to +5 in 20,001-30,000), none after.
  - So the cache timing does not keep pace over a whole game by checks/m4.toml's rule: Ibara fails over its whole list,
    Pink Sweets over 169,106 of its frames, and Black Label shares no picture past 30,209. In Ibara and Black Label
    it follows MAME's recompiler frame for frame for 16,000 and 28,000 frames of play, then one frame of slowdown
    lands differently and the fixed inputs play another credit.
  - Which cycles make Ibara's frame 18,101 miss its vblank under the cache timing and not under MAME's recompiler was
    not found, so nothing was fixed: MAME's recompiler gives a Lua script no instruction trace or cycle count (its
    debugger was not tried: GUESS, with it on the recompiler makes other code), and the runner's cache timing followed
    it exactly for 16,000 frames before. GUESS, as for Pink Sweets below: the code cache MAME empties when its 32 MB
    fill, after which its blocks begin elsewhere.
- **Pink Sweets under the cache timing, against MAME's recompiler** (scenarios/pink-attract.toml, no inputs, so that
  the list's pokes play no part; MAME's recompiler run by throwaway scripts as `oracle.run_mame` runs it, reading its
  registers, words of work RAM, its writes to the clock chip's port and snapshots after chosen frames, against the
  runner's `--watch`, `--cputrace`, `--ram` and `--snap` under `--cpu-timing cache`):
  - **Its pictures differ in small scattered dots.** Pink Sweets' picture changes in every frame in the attract and in
    play (500 distinct of 500 frames in stretches of MAME's own interpreter trace too: sparkles, and the logo's pens
    shimmer, "Pink Sweets in the program"). At frame 2000 of the attract our picture and MAME's recompiler's look the
    same; 1,925 of the 76,800 pixels differ, single pixels and small clumps over the twin and the emblem, the sparkles
    drawn at other places. So any difference of game state shows in every picture, and the 60% rule fails where in
    Ibara (pictures repeated for frames on end) it passes.
  - **The boot follows MAME's recompiler to within a few instructions a frame.** Through the boot's copy (frames 5-40)
    the registers at each frame's end equal MAME's or are a loop iteration apart (the copy pointer R9 one byte apart
    at frames 8, 10, 12, 15, 30, 40; at frames 17 and 20 ours is a block behind at the frame's end and equal again
    the frame after), which is where a frame's end falls among the recompiler's cycle subtractions, not a drift. In the
    serial writes to the clock chip's EEPROM (0x10C00000, the delay loops at 0x0C05C0E0-0x0C05C16E) ours makes 51
    writes in frame 300, MAME's recompiler 51 (52-55 in the frames around).
  - **The first slip is at frame 965, on the NAND loading screen.** A word the loading screen shows (0x0C4AFD02, "sp")
    steps every 3 frames; ours steps in the same frames as MAME's recompiler from 689 to 962, then MAME's steps at 965
    and ours at 966, at 968 and 969, at 971 and 972: one frame late. Work RAM before it differs in a few stack words
    (the delay loops' saved counters) and one game byte at 0x0C5C00C7 in frame 700. The loading screen's own counters
    (`pad 20 04 10` against `20 03 10` at 726; `task 00 02` against `01 03` at 1100) show the same work done at another
    frame. From there the game's double buffer (0x0C5C00AC: 0xAC6339F4 / 0xAC6D3A90) is a frame out of phase: at frame
    2000 ours holds what MAME's held at 2001.
  - **Not found, so not fixed:** which cycles make the step land a frame later. The loading's busy waits run for about
    250 frames, so a difference of a fraction of a frame in all that time is enough, and the scripts here resolve
    only frame ends (a write tap on 0x0C4AFD00-07 saw none of the game's writes there under the recompiler, and a read
    tap on the idle-loop word stops MAME's Lua on its 64-bit data). GUESS, the candidates, both in "The CPU's cache
    timing": the recompiler's code cache, which MAME empties when its 32 MB fill and which the runner does not model,
    and where blocks begin, on which the cycles lost at branches not taken depend.
    The existing case `pink/pink-pace-attract` meets the same: there the picture equals MAME's recompiler's on 0 of
    frames 3301-3600, and the case passes because the attract repeats pictures (60% of distinct pictures found).
- **Results: all three whole games equal MAME's interpreter, every frame and the sound.** `whole_game.py compare`
  (interpreter timing, ibara-headless `--engine interpreter`, against MAME `-nodrc` traced in 2,500-frame pieces from
  states 10,000 frames apart, as above):

  | | Ibara | Black Label | Pink Sweets |
  |---|---|---|---|
  | Frames compared (power-on to 3,000 past the credit) | 98,149 | 96,599 | 176,967 |
  | Work RAM and picture | equal in every frame | equal in every frame | equal in every frame |
  | Sound (one untraced MAME run, `check.audio_difference`) | equal, 26,162,561 samples | equal, 25,749,441 | equal, 47,172,481 |
  | Stages passed | 6 of 6 (stage 2's boss escaped) | 6 of 6 | 7 of 7 |
  | Ending | as in the table above, to the title | as above | as above |

  371,715 frames in all, and nothing differed, so nothing in `runner/` was fixed; the only change to the machine's
  program is `--pokes FILE`. The reads the runner says are not modelled in Pink Sweets' credit (above, and
  0x0040000A-F, the last it named) leave work RAM and the picture as MAME's in every frame. What this does not cover:
  a credit lost without the cheat (none was played to its end), player 2 and the second loop; the cache timing is
  above ("Pace over the whole lists").
- **The replay** (`whole_game.py replay`, the recompiler engine, `GAME.crc`: MAME's work RAM and picture CRCs once a
  second, 1,636, 1,610 and 2,950 of them, 41 to 74 KB a game): all three pass. Not "a minute or two a game" on this PC
  as it was: the three side by side took 185, 194 and 454 s, and Ibara alone, run again, 796 s on the clock for 148 s of
  CPU time (user) and 19 s (kernel). The time is the machine's own (`--speed-out`: run_frame took 774 of the 796 s), most
  of it in stalls of 2.7 to 12 s in single frames, at other frames in every run, while other tasks' checks filled the
  PC; frames' median 0.9 to 2.5 ms a 10,000-frame stretch. Not measured on a quiet PC.
- **The Mac** (`ibara mac check checks/m1.toml`, this tree): `boot-devices-to-clock-read` and `boot-to-picture` fail
  at frame 33 there (work RAM 8e7da42c, the reference df7f06d4), the frames that read the clock chip; they pass on this
  PC. Not looked into: this task changed only the runner's option parsing (`--pokes`), which no check uses. The whole
  check on the Mac stopped first at a scenario whose reference it cannot make there.
## Two boards on one thread (the `exec-memory` task, 2026-12-24)

Found on 2026-12-23 by the practice screen's Black Label group on the Mac: SIGBUS in generated code, every time.

- **The cause.** On Apple Silicon `ExecMemory` (runner/recomp/exec_memory.cpp) maps its code with `MAP_JIT` and
  switches between writing and executing with `pthread_jit_write_protect_np`. That switch is the **thread's**, for
  every `MAP_JIT` page, not one mapping's. The constructor tested executable then writable, and `reset()` (every state
  loaded: `MachineEngine::state_loaded` forgets all code) made the first chunk writable; both left the thread at
  writing. A thread that runs two boards (the practice screen, a replay beside a credit), or makes the probe of
  `recompiler_available` beside a board, then ran a board's next block from pages it could not execute: SIGBUS.
- **The correction.** The thread is at executable whenever control leaves `ExecMemory`: the constructor tries writable
  first and executable last, `reset()` changes nothing under `MAP_JIT` (`if (!kMapJit) protect(...)`), and only
  `generate()` switches to writable, while it writes, and back. Windows (`VirtualProtect`) and Linux (`mprotect`)
  protect each mapping's own pages and keep their behaviour; their constructor's test now also ends at executable on
  the first page, which `generate()` makes writable again before it writes there.
- **The check.** The self-test's `engine-two-boards` (group `engine-same`, on the group's own thread): Ibara on the
  recompiler, cache timing, alone from power-on with the credits' presses (the coin at 1500), a state at 1400 and one
  at 1700, to 2000; then boards A, B and C, each from the state at 1400, in turns on one thread: A runs, B is made, A
  runs, B runs, C is made, A and B run, C runs, B loads the state at 1700, then the three in turns of 75 frames to
  2000. Every frame of each is the alone board's in work RAM, picture and sound. About 4 s.
- **Tried on the Mac** (Apple Clang, arm64): with the correction the group passes, `engine-same` too. Without it (the
  old constructor and `reset()`), the group's process ends with SIGBUS (exit -10) in this step; with the constructor
  corrected and the old `reset()`, the same. Windows and Linux were not tried here; their code is unchanged but for
  the order of the constructor's two protections.

## The Practice screen (the `practice-screen` task, 2026-12-24)

The page is `ui_practice.cpp`, the program's side `app_practice.cpp` (`practice_state.h`); the engine (`practice.*`)
is used as it is.

- **What each game offers**: a row for each value `PracticeGame::has` holds and nothing else. Ibara: lives, bombs,
  shot power, options and their type (7), medal chain, rank. Black Label: the weapon (2) and its custom type (A–D),
  lives, bombs, shot power, options, medal chain, rank. Pink Sweets: the character (4), lives, shot power (given as the
  game's own power items, so it is raised, never lowered, from what the start has), options, shield charge (by
  eighths), rank. Bomb pieces are not offered (the task's list is power, bombs, lives, medal, shield).
- **What is usual** (each place's values until the player changes one): measured with the headless runner (factory
  EEPROM, cache timing) at each game's first frame of stage 1 (Ibara frame 1881, Black Label 2111, Pink Sweets 2059):
  lives 2, bombs 0, shot power 0, options 0, medal 0, shield 0 in all three; so stage 1's start offers those. Further
  on, lives and bombs stay as a credit begins and the medal chain at none (a chain is the player's own doing).
  GUESS: shot power, options and the shield at their most for every later stage and every boss, as a player who got
  there mostly has them; not measured from players' replays (the replays read for the rank do not keep them). An EEPROM
  whose operator settings give more lives at the start still shows 2: the page sets every value it shows, so the board
  holds what it showed either way.
- **The rank's gauge** is drawn as play draws it: Ibara's and Pink Sweets' as the rank gadget (`rank_fill`), empty at
  the top the difficulty gives (read from the board behind the menus, `rank_tops` + step × difficulty; 0xE00000, the
  factory difficulty's, while the table is not there yet); Black Label's as the game's own gauge (empty at 0xFFFFFF).
  Left and right move it by a fortieth of the gauge and stop on each mark they pass. The marks: the player's lowest,
  usual (the median) and highest from `rank_offer`, or with no replay reaching the place one mark, the reference
  credit's (`rank_table`). The line beside it says what the choice is against those marks. A rank easier than the
  ceiling the game holds becomes the ceiling (`practice_set_values`), as play would.
- **The pictures**: made on a worker the first time the page opens (each stage's start 150 frames on, then each boss
  90 frames after it comes) and kept in `{data}/<game>/cache/practice-<entry>.bin` (the upright 240 × 320 picture,
  deflated). A boss's picture runs its stage on from its start with nothing pressed and the ship kept from harm as
  `practice_start` keeps it (the game's own time without harm held up, a life lost given back), to `boss_here`: done in
  the worker's own loop rather than by a boss start, because `practice_start` cannot be stopped and a boss start takes
  20–40 s, which leaving the page or quitting would have to wait for; this loop stops within a frame. The worker waits
  while a start is being made, and stops when the page is left (a stage start it is in, a few seconds, runs out).
  Measured here (this Linux PC, the group `practice-screen` alone): stage 1's picture within the group's first
  seconds, the stage 2 start from the page 6.1 s.
- **From your own run**: the player's replays, not practice credits (their start was chosen, not played, and
  `ReplayPlayer::seek` does not move its index of writes, so a seek in one would miss the writes before it). A replay's
  moments come from `ReplaySeek` (its worker, or the moments file beside it); the moments listed are the credit's
  start, stages, bosses (100,000 and up the stage's boss, below a mid-boss), lives lost, bombs, extends and continues.
  The moment's picture is a board of the replay's seeked on a worker to the frame before it and that frame played, so
  it is the frame's own picture and the board taken over is the replay's own there. Take over here moves that board
  into play and cuts the recording at the frame as `practice_take_over` would have made it by playing from power-on
  (presses let go by then, those held, the writes; Casual; "take over at FRAME of FILE"): the same credit in under a
  second instead of the whole replay played again. The group checks the board against the replay's own playback to
  that frame (work RAM's CRC) and the picture shown against the board's.
- **The replay bar**: there is none yet (the `replay-screen` task has not been done). Its one button is the replay's
  pause menu's Take over here, a press from the pause; it takes over the board watched where it is, in the same way.
- **In practice**: a plate (PRACTICE, the place, this sitting's tries and best score, the Start again binding); Start
  again is a binding of its own (`practice_again`, F5 and the pad's LT; LB is the rank story's, whose note never shows
  in practice, but the Controls page would mark the two red as sharing it), in play and on the pause menu, through `PracticeCredit::again`. After a life lost (the ship's
  state going to 0xE0, `MomentWatch`) or a game over a panel shows the binding for 4 s. Each try's replay is kept like
  any other credit's. The pause menu in practice offers Start again and Change the start (back to the page, the board
  behind the menus powered on again). Boss starts are kept in memory for the next try (`PracticeKeep`); after three
  bosses the keep is let go (each kept state is some 40 MB).
- **Casual, said once**: before the first practice start ever, a dialog says a practice credit earns nothing; once
  answered `practice_told = true` is kept in settings.toml and it is not shown again. A first practice start from a
  replay's pause (Take over here) gets the same dialog, over the pause.
- **Remembered**: the last choice for each game (tab, place, ship, values, rank, the replay and moment taken over) in
  `{data}/<game>/practice.txt`, written as it changes. The page opens on the list of replays (Change the start after a
  take-over too), the replay taken over from selected; opening it selects the moment taken over once its moments are
  found. The group reads the file back as a new start would (the page given nothing, the moment moved to the replay's
  last) and checks the page lands there.
- **A start being made** cannot be stopped (`practice_start` has no way to be asked), nor a stage start the pictures'
  worker is in: Back lets a start go and its credit is dropped when it is done. Nothing in the menus waits for them: a
  pictures' worker asked to stop runs out beside the next one as the page opens again, and a game's practice let go
  (another game chosen, the game stopped) is kept until its workers are done. Only quitting waits, with the window
  already hidden, so the program is gone for the player meanwhile (up to a boss start's 20–40 s just after one was let
  go).
- **Two recompiled boards on one thread, on a Mac (Apple Silicon).** The group `practice-screen-blk` ended on SIGBUS
  (signal 10) on the owner's Mac, half-way, and nowhere else. `runner/recomp/exec_memory.cpp` keeps the recompiler's
  code in one `MAP_JIT` mapping there, whose writing and running `pthread_jit_write_protect_np` switches for the whole
  thread, not for one board; and `ExecMemory`'s constructor and its `reset()` (each state loaded: `forget_all`) end
  switched to writing, until that board next makes code. A second recompiled board made on the thread the board behind
  the menus plays on (the run tab's preview board) so left that thread unable to run the menus board's blocks, and the
  menus board faulted at the first block it ran without making one first: a matter of what its game was doing, hence
  one game of three. On Windows and Linux each board's pages are protected on their own and nothing is shared. The
  program now puts the thread back to running (`jit_run_here`, practice_state.h) after making or seeking such a board;
  the better fix is in `exec_memory.cpp` (end each switch to writing with the thread switched back to running), outside
  this task's paths. Only the build of it was tried here (Linux, where it does nothing).

## The replay's bar (the `replay-screen` task, 2026-12-23)

`app/src/app_replay_bar.cpp` (keys, pad, mouse, the jump), `ui_replay_bar.cpp` (its look), `replay_marks.*` (marks
from the seeker's moments), the replays page's "Start at" (`ui_replays.cpp`). `replay_seek.*` is used as it was.

- **A seeker for every replay watched**: `watch_replay` opens a `ReplaySeek` on the replay (kept while the Replays
  page shows, so watching the same one again starts at once; closed when play or the page ends). Its worker is low
  priority and in the background. In the self-test only the `replay-screen` groups open one (at normal priority, a
  budget of 384 MB): with one for every replay any group watched, the whole run would carry a worker a replay (a core
  and hundreds of MB each) and the other groups' timing would change. While every replay had one, Black Label's own
  group took 218 and 814 s beside the others on a loaded Windows PC, and once on the Mac did not finish in 40 minutes
  (71 s in the runs before and after, alike with the workers); the cause of that one was not found.
- **The step**: left and right go by 301 frames, not 300: at 60.024 frames a second 300 frames are 4.998 s, and the time
  shown (whole seconds) would sometimes move by 4. Held, it repeats after 0.40 s every 0.08 s, three steps at once
  after 1.6 s and six after 3.2 s; the jump is made once the keys have been still for 0.12 s and the bar has been drawn
  showing where it goes, so a held key does not seek at every step.
- **Marks**: a stage (the credit's start is stage 1, each stage moment after it), a boss (a `kBoss` moment whose core is
  worth 100,000 or more, "Achievements for Black Label and Pink Sweets"; less is a mid-boss), a life lost, an extend.
  Bombs, continues and game over are not marked (they would crowd the line; a credit of the self-test's presses has
  7 lives lost in two minutes). A press on passes a mark within 0.5 s ahead; a press back within 1.5 s after a mark
  goes to the one before it, so pressing back twice quickly walks back through them.
- **A place not reached yet**: the bar says so ("Not ready yet...") with a pulsing ring where it will go, and the
  replay plays on meanwhile; the jump is made as soon as the worker's `reached()` passes it. If the worker has
  stopped on a problem (`ReplaySeek::problem()` set while `done()` stays false), the bar says the place cannot be gone
  to, with the problem, and lets it go, rather than waiting for ever.
- **The pointer's tip** (the time and the mark under the mouse) is in the bar's first row, not above the bar: above
  it, it lay over the gadgets beside the picture (wide) or in the band below it (upright). The row names the fresher
  of the two: the tip when the pointer moved after the last mark gone to by a key, else that mark.
- **The replays page's "Start at"** needs about 104 of its 1080 units under the details. A casual replay with a stage
  and a score left 2 too few at 1920x1080 and upright (its badge sits above the note), so the details' gaps close up
  as needed (never below 78%). A start is chosen, and the keys offer one, only while its marks are drawn.
- **The self-test's board in real time**: in the self-test the app runs a board frame every loop, flat out (some 300
  frames a second), which outran the worker and played the replay to its end before a place ahead could be reached.
  So the `replay-screen` groups set the loop to the clock (`real_timing_`), and their slow-motion and plays-on checks
  measure frames against the clock.
- **Hiding nothing**: the bar is drawn only while it shows (a key, the pad or the mouse touched; gone 3 s after, faded
  over 0.35 s), so away it covers none of the board's picture, wide or upright (measured: 0 pixels of the footprint
  differ from the picture alone). Upright, it lies over the band below the picture (the gadgets' lower row); its plate
  is opaque once shown, since at 95% the gadgets' bright words still showed through so dark a plate.
- **Measured** (the `replay-screen` groups; a credit of the self-test's presses to the first boss, 1:49–2:10): every
  jump landed on the straight playback's frame (work RAM and picture), 1700–2750 frames checked a group; jumps took
  0.08–1.28 s on the Windows PC (loaded) and 0.08–0.48 s on the Mac; the worker played 160–300 frames a second beside
  the shown board. Alone the Ibara group took 63–68 s on the Windows PC, the Black Label and Pink Sweets ones 40–43 s on
  the Mac; beside their games' own groups on a loaded Windows PC 83–519 s. Slow motion measured 26–30 frames a second.
- **The marks by game** in those credits: Ibara 1 stage, 1 boss, 7 lives lost; Black Label 1, 1, 5; Pink Sweets 1 stage,
  1 mid-boss, 6 lives lost (its recording stops 600 frames after the first boss moment, which there is the mid-boss,
  a core worth 50,000 as above).

## The program around the board (the `light-frame` task, 2026-12-23)

Measured first on **the owner's Mac (Apple Silicon M-series, Apple Clang, SDL3's Metal renderer)**, the window hidden,
by the group `light-frame` with `ROSEGARDEN_MEASURE_FRAME=1`; each game a start with full gadgets and side art, pressing
scenarios/long-play.toml's presses. `render_count.h` (force-included: `-include`, `/FI`) counts each SDL draw call,
texture made, upload and target set; `loop_cost.h` counts `operator new` on the loop's thread; `LoopCost` takes each
part's thread CPU time. "Outside the board": the loop's thread time less the board's frames, run-ahead, the self-test's
probes and the waits.

- **Before**, a frame at 1920 x 1080: outside the board 1.66 ms (Ibara; 1.64 to 1.85 at other sizes and filters);
  renderer calls 611 / 439 / 565 (Ibara / Black Label / Pink Sweets); allocations 880 / 912 / 705. Paced with vsync
  the loop's thread took 43.8% of a core, 41.2% minimised (pictures still drawn). At rest the menus woke every
  millisecond (SDL's event wait polls open joysticks each 1 ms).
- **After**, on the Mac: outside the board 0.87 to 0.96 ms flat out (0.65 to 0.91 over six sizes and filters); calls
  322 / 116 / 323; no texture made in play, one upload a frame. Paced: play 26 to 39% of a core, minimised 17 to 42%
  with nothing drawn, menus at rest about 1%. Paced, Black Label and Pink Sweets measured 1.2 ms a picture there; a
  later measure on Linux (below) finds pacing itself adds no work.
- **What changed.**
  - *The screen kept* (`play_canvas.*`): a ground texture (black, side art, each panel's frame and column) redrawn
    only when its key changes (`GameScreen::ground_key`, `Gadgets::ground_key`), and a side texture where a panel is
    drawn again only when its key changes (`Gadgets::panel_key`, FNV-1a over all it shows), its box first put back
    from the ground. Each frame: four strips of the side around the game, then the picture. About 5 of 11 panels
    change a frame. The ink log's probe still draws whole.
  - *The picture* turned upright in 16 x 16 blocks, not uploaded when unchanged.
  - *No memory per frame outside the board*: kerning and advances cached; shapes' vertices, the gadgets' reading
    (`read_play`), the lettering's layout and the plan's list of panels (`plan_gadgets`, side by side) kept or held
    in place; `InkLog::Region` copies its name only while the log is on (each panel's 16-to-21-letter name was a heap
    string each draw). Left: the plan of an upright screen (bands) still builds lists.
  - *Waits*: `SystemClock::wait_until` sleeps once to short of the moment by a guard (the latest late wakes of long
    sleeps, let down slowly; 0.3 to 4 ms), then in short sleeps of at most 0.25 ms, each aimed short by the mean
    lateness of short sleeps, so the last wake falls about the moment. `SDL_DelayPrecise` slept 1 ms at a time and
    spun the last part. With no refresh known (Linux and macOS until a present waits) the pacer sleeps once to each
    frame's moment; it looked every millisecond before.
  - *Pads*: SDL's auto update off; the loop updates them once a loop, the rest (`wait_idle`) every 8 ms, SDL's poll
    sentinel left out of the look (counted, it ended every rest).
  - *Hidden* (minimised, hidden or occluded): nothing drawn, the board and sound paced by the clock.
- **The step** `light-frame` (phases 76 to 78). 300 frames at 1920 x 1080 a game: calls at most 450 a frame (Black
  Label 200), 800 in one; no texture made; one upload a frame; heap allocations outside the board at most 2 a frame,
  all of the thread's at most 500. Then: 9 pictures kept against whole, pixel for pixel; paced 1.5 s, at least 30
  waits slept and at most five loops a board frame, with the cost outside the board told paced and flat out, and a
  fixed piece of work timed in each (`fixed_work_ns`: how fast the processor runs the thread then); in Ibara's start,
  90 waits of `wait_until` and 90 of `SDL_DelayPrecise` turn about: no more wakes over 1 ms late than it (give or
  take 4), not earlier on average by over 0.15 ms than the moment, or than it where it wakes early (against a late
  `SDL_DelayPrecise`, waking on time is not reading early: 1.23 ms late against its 2.51 in one run); when
  `SDL_DelayPrecise` itself wakes over 1 ms late in more than a quarter of its waits, the computer is too busy to
  tell, and the lateness is told, not held; minimised, nothing drawn; restored, drawn at once; the pause menu at rest,
  at most 2 pictures and 20 loops in 2 s, what woke it named; Down answered next loop. Waits for rest give up by the
  clock (10 s), not a count of loops.

### On the owner's Windows PC, after the merge (2026-12-24)

Merged onto the bullet marks and Practice: the picture's upload keeps both (the marked picture is sent each frame it
is shown, the plain one only when it changed). Three runs of the group `light-frame` on the owner's Windows PC, the PC
busy with other work at the time (`blk` alone took 307 s in one run, 39 s in another):

- With 90 waits of each turn about, `SDL_DelayPrecise` woke over 1 ms late in 71 of 90 and `wait_until` in 82 (both
  about 15 ms late on average): the comparison failed on a starved computer, so it is now held only when
  `SDL_DelayPrecise` keeps 1 ms in three waits of four.
- On a quieter run, `wait_until` woke 123 us early on average against `SDL_DelayPrecise` 45 us late. Its short
  sleeps stopped once what was left was no more than their mean lateness, which ended every wait early by up to
  that much (short sleeps wake later on Windows than on the Linux computer: there 3 us early). They now sleep again
  while more than half of it is left, the shortest sleep where less is left than its lateness. The next run: 1232 us
  late on average against `SDL_DelayPrecise` 2512 us (12 and 16 waits over 1 ms late), the PC busy again.
- Counts in the first run: calls 325 / 120 / 324 a frame, textures made 0, uploads 1.00, allocations outside the board
  0.30 / 0.53 / 0.11 a frame. Paced, outside the board 0.46 / 0.44 / 0.48 ms a picture, 0.32 / 0.26 / 0.35 flat out,
  under the 1 ms target; the pause menu at rest drew 0 pictures in 2 s, in 8 loops.

### Finished on a Linux computer (2026-12-24)

The Mac lost power while the review's findings were fixed; the rest was done and measured on **a small shared Linux
computer (Ubuntu 24.04, x86-64, 6 cores, GCC 13, SDL's offscreen driver, software renderer)**. A comparison block
marked TEMPORARY, left in `wait_until`, still called `SDL_DelayPrecise`: removed. clip-pace is left to the task
`clip-pace-steady`.

- **light-frame** (one run, first-starts beside it): calls 325 / 122 / 324 a frame; allocations outside the board
  0.08 / 0.22 / 0.09 a frame (2.7 to 2.9 before the plan and the ink regions were cut, 4 a frame of them the plan's),
  the board's own 278 / 316 / 240 (its recompiled code under runner/, not changed here; up to 5,900 in one frame).
- **Paced against flat out**, the same run: outside the board 0.77 / 0.68 / 0.69 ms a picture paced, 1.18 / 0.82 /
  1.25 flat out (the flat stretch shared the computer with first-starts); the fixed piece of work 26.0 to 26.9 us in
  both. A run alone earlier: 1.62 / 1.44 / 1.71 paced against 1.58 / 1.38 / 1.59 flat out, fixed work 26.5 against
  26.6, while the board also took 25% longer than in other runs: this computer's load moves both alike. Paced, the
  program does no more work outside the board than flat out; on this computer it stays under 1 ms when the computer is
  not crowded. The Mac's 1.2 ms paced remains its own: GUESS a slower clock when lightly loaded, which the fixed work
  now shows in every gate run. NOT MEASURED here on the owner's Windows PC; the gate's report of this step there gives
  its paced cost.
- **Waits**: paced, about half woke early by 20 us and half late by 12 us on average (47 us at most). Turn about,
  `wait_until` 3 us from the moment on average (one wake 1.35 ms late), `SDL_DelayPrecise` 5 us (0.12 ms at most).
- **input-delay** fails on this computer on rows of its made-up clock, which never calls `wait_until`: the run-ahead
  row's first loop (making the quick state, as HEAD does) takes about 100 ms; the 60 Hz vsync row's p95 went from
  26.8 to 46.4 ms over four runs of one tree. The row through the changed pacer path passed every run alone (26.8 to
  28.2 ms against 37.5). NOT VERIFIED whether HEAD passes here.

## A self-test that says the same on a busy computer (the `steady-selftest` task, 2026-12-23)

Done on the Mac (Apple Silicon, Apple Clang) alone: the failures were seen on the Windows gate, and Windows and Linux
are untried here.

- **What woke the idle menu: not found, and not reproduced on the Mac.** Over every run here, `idle-redraw` drew 0
  frames in its three idle seconds (12 to 15 loops): alone, beside 10 or 20 processes spinning on every core at the
  same priority (`local/burn.py`, `local/loaded.py`), and as five copies of `first-starts` at once. Windows, where it
  failed, is untried. What is known:
  - **One wake explains either count.** Under `--selftest` a loop that draws does not rest: there is no vsync, and the
    loop's own rest is for a player's run alone (`app_loop.cpp`, `!selftest_mode()`). So a single poke, which draws
    for 1.3 s, makes as many frames as the computer can draw in 1.3 s. Here, a poke put in the window on purpose drew
    157 frames (about 120 a second); a PC drawing fast makes thousands, a busy one fewer. 239 and 5,048 frames are
    each one wake (or two) on a slower or faster turn, not a stream of events. (An earlier draft of this note read
    the counts at 60 frames a second; that was wrong.)
  - **What can wake it once in the window**, the self-test sending nothing in it:
    - A thread's result: the art, a ROM set's check, a picker, the update, a card's art. On a busy PC a thread
      finishes later, and its result can land in the window where alone it lands before. Now waited for: `settled`
      wants no work under way on a thread (the art, a check, a picker, the update and its offer, a card, a screenshot,
      a state) before the window begins.
    - A note shown just before the window: `settled` waited for the pokes and the menus' motion, not a note, which
      draws for its 2.9 s. Now waited for.
    - An event from the PC that can change what is shown: the hidden window's own events (shown, exposed, focus), a
      key. These cannot be waited for. A window whose every picture was drawn for such a thing (or a thread's result)
      is measured again, three windows at most (below).
    - Events about things the program does not use or show, which woke it before this task: a keyboard, mouse or sound
      device coming or going, a pad's raw joystick events, sensors, the battery, the clipboard, the theme, pads the
      self-test does not take up, and the PC's own screens (the self-test's one screen is made up; each of the PC's
      screen events ran `App::screens_changed`, which always poked). Now ignored (`event_shows`). Seen here once the
      steps named their events: the Mac's own screen sent event 0x158 (`SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED`)
      during the idle windows, which before this change woke the menu for 1.3 s.
  - **So that the next failure names its cause**, `idle-redraw` and `idle-stick-still` say what each picture was drawn
    for ("input", "the art", "a note", "motion", "a pad's direction", ...) and every event type that came, marked
    "(shows nothing)" when the menu ignores it (`App::wake_counts_`). A failure on the Windows gate will say which.
  - **`idle-redraw` measured again when the PC woke it.** A window whose pictures were all drawn for something from
    outside the self-test ("input", which it sends none of in the window; a thread's result) is measured again, three
    windows at most; the note gives each try. A picture drawn for anything else ("motion", "a note", "the live game",
    ...) fails at once, as do too many loops with nothing drawn.
  - **Loops woken for nothing shown are not counted.** The step's limit of 30 loops in three seconds is that the loop
    sleeps. An event the menu ignores still ends the idle wait (`SDL_WaitEventTimeout`) and makes a loop, so a PC
    sending its device or screen events could pass 30 with nothing drawn. Such loops (events came, none shows, nothing
    drawn: `App::quiet_loops_`) are left out of the count and named in the note. A loop that does not sleep at all
    has no event and is still counted. `idle-stick-still` now has the same limit, and wants at least 4 such loops, which
    shows its stick's motion reached the program: here 13 loops counted and 11 woken by the stick alone.
- **Could a player's menu be kept awake the same way? Yes, and that is fixed.**
  - A single wake for a thing that does change what is shown (a thread's result, the window shown again, a key) is
    right for a player as well, and costs little there: a player's loop draws at the display's rate (vsync), so 1.3 s
    of drawing is about 78 frames, then it sleeps again. That is not a fault. What was a fault is the stream below.
  - A pad whose stick never rests quite still sends axis motion all the time. Each event poked, so an idle menu drew 60
    frames a second for as long as the pad was in. This is common on worn pads, and on some pads with motion sensors.
  - Fixed: an event now wakes the menu only when it can change what is shown (`event_shows` in `app_events.cpp`).
    - A pad axis counts only when it crosses half its travel either way (`Input::axis_crosses`), which is the point
      where it presses or lets go of a direction. A held direction pokes on its own from `poll_pad_directions`.
    - A pad counts only when the program takes it up (`Input::takes`).
    - The events listed above (devices, raw joystick, sensors, battery, clipboard, theme) do not count.
    - A screen's event counts only when `screens_changed` says something shown changed: the screens' list, the window
      moved or resized, or a note.
    - Under `--selftest`, the PC's own screens' events are skipped unless the start made up screens of its own
      (`--screens`, the screen picker's starts).
  - New step `idle-stick-still` (group `first-starts`). The title menu sits idle, with the virtual pad's left stick
    moved by a tenth of its travel at most every 50 ms for three seconds (at least 4 moves wanted). At most 5 frames
    may be drawn. Then the stick is pushed down past half: the selection must move by one, and at least 8 of the next
    10 loops must draw. Here: 12 moves, 0 frames drawn, 24 loops, then 10 of 10 drawn.
- **`pace-by-clock` (551 frames in 10 s).** Real time is the point of this step, so it now notices when the program
  lacked the processor.
  - `App::frames_due` runs at most 4 board frames a loop. A loop later than about 50 ms therefore loses frames for
    good, and a PC busy with other work can make the program's loops that late.
  - Each loop compares its gap on the wall clock with the main thread's CPU time over the same gap. A loop over
    50 ms late, where the thread spent more than half the gap off the processor, counts as one the computer held back.
  - A wrong count with such loops in it is measured again, up to five times in all.
  - A wrong count with no such loop fails at once. So does one wrong in all five tries, with "the computer did not give
    the program the processor in any try".
  - The note gives each try, the number of loops held off, and the longest.
  - A try is right when its frame count is 600 +- 3 and the middle of the speed gadget's readings is 59.5 to 60.5 (the
    rule integration added meanwhile); either one wrong, with a loop held off, is measured again.
  - On Windows the thread's CPU time (`GetThreadTimes`) moves in the scheduler's ticks, about 15.6 ms, so one loop's
    figure is rough there. A loop held off for more than 50 ms still shows: its gap is more than twice the size of the
    tick, and the CPU time over it is mostly 0. Untried on Windows.
- **Every step that measures real time, waits a fixed number of loops for work on a thread, or has a limit in
  seconds:**
  - *Changed to wait for the thing itself, with a limit only against never (`SelfTest::stage_waited`, the wall clock
    since the stage began).* Before, these waited a number of loops. A busy computer slows the worker thread, not the
    loop, so the loops ran out while the work was still going on.
    - The screenshot written on a thread: `screenshot-native` (`first-starts`), `blk-play`, `pink-play`. Before: 600
      loops. Now: 120 s.
    - A ROM set's check on a thread: `blk-wrong-set`, `pink-wrong-set`, `start-args-bad-set-said`. Before: 1,200
      loops. Now: 120 s.
    - The welcome screen after a check: `start-args-open-select`. Before: 1,200 loops. Now: 120 s.
    - A switch to another game, which checks its set again on a thread: in `blk`, `pink`, `select` (`title-games-entry`) and
      `loudness` (`game-volume-trim`). Before: 1,200 or 3,000 loops. Now: 120 s.
    - The art cut on a thread: `loudness`, `zip-in-zip`, `first-run-romset`. Before: 3,000 loops. Now: 150 s since the
      stage began, as the other groups' art waits are 150 s since the start.
    - The game select page in the session starts: `ach-session-*`. Before: 600 loops. Now: 120 s.
    - What the credit sent reaching the pipe, whose reader is a thread: `ach-session-*`. Before: a fixed 30 loops. Now:
      at least 30 loops, then until the pipe holds as many `event` and `lboard` lines from the credit as it reported,
      with a 60 s limit.
    - The sound device's last mix: `loudness-equal`, `menu-sound-level`, `game-volume-trim`. Before: 5 ms after the
      streams emptied, then read. Now: the device's thread counts its mixes (`Audio::mixes`), and the read waits for
      two mixes after the streams empty (the last piece, then the limiter's 2 ms). The limit is 60 s, up from 20 s.
  - *Changed to measure in loops, not time.*
    - `idle-redraw`, after the press: before, the frames drawn in the next 0.3 s, at least 5. Now, at least 8 of the
      next 10 loops must draw: a loop that does not draw sleeps a quarter of a second, so ten loops come either way.
    - `idle-redraw`, the held d-pad: before, measured from 1.7 s to 2.5 s after the press. Now, 40 loops from 1.7 s.
      Under the self-test the menus' clock is the loop count, so the repeats come every 4.5 loops whatever the PC
      does. At least 3 moves and 5 frames are still wanted.
    - `update-dialog`: before, the page within 5 s of the wall clock. Now, within 120 loops, since the offer is made by
      the loop itself a loop or two on.
    - `title-games-entry` (Quit in the menu ends the program): before, the start had to end within 20 s of Quit on the
      wall clock. Now, the start must have ended by itself and not been stopped by its time limit
      (`SelftestLog::last_start_stopped`), which is the thing the 20 s stood for.
  - *Real time is the point, measured again:* `pace-by-clock` (above).
  - *Wall-clock limits on idleness, kept, with what the PC does left out:* `idle-redraw` and `idle-stick-still`'s
    three seconds. A busy computer can only make fewer loops in them by itself. What it can add, it adds from outside:
    an event, or a thread's result coming late. `settled` now waits out a note and every thread's work before the window,
    loops woken only by events the menu ignores are not counted, and an `idle-redraw` window woken from outside is
    measured again, three windows at most (above).
  - *Left as they were, already waiting for the thing itself with a limit only against never:*
    - Ibara's art, 150 s since the start, in every group.
    - The cards cut in `blk` and `pink` (`cards_.busy()`, 120 and 240 s).
    - The game data panel's check (`until(check_done, 60)`).
    - The child programs: `run_program`, 60 to 300 s against a hang, in `packaging` and `log`.
  - *Left as they were, measuring something a busy PC does not change:*
    - The start's own limit, which is the process's CPU time (`start_share_ns`).
    - The menus' navigation waits, in loops, whose work happens in the loop itself.
    - The hold of Start before a ROM set, which uses the menus' clock (loops).
  - *Only reported, never checked:* the engines' timings in `engine-same` and the boot's.
  - `state-slots` was left alone (another task is changing it).
- **Each change, broken on purpose, run, and put back** (all on the Mac; the groups named ran with
  `ibara smoke --only`):
  - Pad axis motion counted as input again (`event_shows` returning true): `idle-stick-still` failed, 332 frames drawn,
    "input 332".
  - `wants_draw` ignoring pokes: `idle-redraw` failed (0 frames drawn after the press, 0 while the d-pad was held), and
    so did `idle-stick-still` (0 drawn after the push past half).
  - The held d-pad's repeat not poking: `idle-redraw` failed, 0 frames drawn over the 40 loops.
  - The menu always drawing (`wants_draw` true on any menu page): `idle-redraw` failed, 362 frames, "drawn for: motion
    362". `idle-stick-still` also failed, 361 frames.
  - The idle wait not sleeping (its time out multiplied by 0): `idle-redraw` failed, 217,175 loops in three seconds.
    Again after quiet loops were left out of the count: `idle-redraw` failed on its first try, 235,192 loops with
    0 left out; `idle-stick-still` failed, 223,512 loops.
  - A wake from outside in every window (`poke("the art")` 1 s into each, as a thread's late result would):
    `idle-redraw` failed after three tries, 157 frames drawn in each, each try named "the art 157".
  - The menu always drawing, after the tries were added (`wants_draw` "motion" on any menu page): `idle-redraw` failed
    on its first try, 361 frames "motion 361", not measured again; `idle-stick-still` failed, 362 frames.
  - Pad axis motion counted as input again, after the loop limit was added to `idle-stick-still`: it failed, 332
    frames drawn, 334 loops counted.
  - The update never offered: `update-dialog` failed ("NO update dialog").
  - The screenshot never written: `screenshot-native` failed once its 120 s wait ran out.
  - The board paced 8% slow (`frames_due`'s rate × 0.92): `pace-by-clock` failed, 554 frames, "the program had the
    processor throughout". It took one try: with no loop held off, it is not measured again.
  - The sound's pushes cut by a tenth: `loudness-equal` failed with "the sound was CUT SHORT" for Black Label and Pink
    Sweets, and `game-volume-trim` failed too.
    - Ibara's sound was not flagged. The dummy sound device at timescale 0 appears to pad what is read with silence at
      the end, so the length check does not see a short push there. That weakness was there before this task and is
      left as it was.
  - The achievement events never sent (`rl_ach_event` doing nothing): `ach-session-ibara` failed ("the pipe has 1 of
    them ... NOT the same").
  - Quit in the menu ignored: `title-games-entry` failed ("Quit chosen in the menu did NOT end the program"), and that
    start was stopped by its limit after standing still for 240 s.
- **Under load (the Mac, 10 cores), with the final code: 10 of 10 rounds passed.** Each round was every
  touched group (`first-starts`, `gadgets`, `blk`, `pink`, `zip`, `loudness`, `select`, `session-*`, `screen-picker`,
  and `base`) through `ibara smoke --only`, beside 10 processes spinning at the same priority, one a core
  (`local/loaded.py`). The Mac was also running other workers' checks, so groups queued for the machine's slots: a
  round took 6 to 52 minutes, its groups 13 to 219 s each.
  - `idle-redraw` drew 0 frames in its first window in every round: 12 loops counted, 0 left out, then 10 of 10 drawn
    after the press. It never needed a second window.
  - `idle-stick-still`: 0 frames drawn, 12 or 13 loops counted, 11 to 14 woken by the stick's motion alone, in every round.
  - `pace-by-clock`: 597 or 598 frames on its first try in most rounds. In round 4 the program was held off the
    processor: try 1 got 593 frames with 2 loops held off (the longest 104 ms), try 2 got 593 with 1 (131 ms), and try 3
    got 598. That is the case the step is built for: without the tries, that round would have failed.
  - The ten rounds ran in two batches of five (the first stopped by a time limit after its fifth). In the second
    batch, `pace-by-clock` got 597 or 598 frames on its first try in all five rounds.
  - Earlier the same day, before the final changes: three rounds of the same groups beside 10 spinners passed, and
    one of them needed `pace-by-clock`'s second try (578 frames with 4 loops held off, the longest 213 ms, then 597).
  - **Windows and Linux are untried here.** The failures were seen on the Windows gate, and the self-test there is run
    with other checks beside it; whether `idle-redraw`'s wake was something these changes handle can only be told by
    the gate: the step now names what woke it if it fails again.
- **Three steps that failed on the Mac** (`pink-ach-six`, `pink-gadgets`, `blk-gadgets`) failed the same way without
  this task's changes; they were the steps' own old rules, corrected on integration since (task `mac-selftest`), and
  this task's work was moved onto that code.
- **Moved onto the split files** (task `split-files`): `event_shows` and the event pump are in `app_events.cpp`, the
  loop's named pokes in `app_loop.cpp`, the idle steps and `update-dialog` in `selftest_launcher.cpp`, the screenshot
  wait in `selftest_display.cpp`, `SelftestLog::last_start_stopped` in `selftest_groups.h`.
- **Merged with the gadgets' own screen** (task `gadget-screen`): the event pump decides first whether an event shows
  anything (and counts it for `idle-redraw`), then lets the gadgets' window keep its own events. `screens_changed`
  still marks the gadgets for drawing again on every screen event, but wakes the menu only when something shown
  changed. The loop keeps the other task's timestamps (`read_at`, `frames_done`) beside the named pokes. On the Mac,
  `ibara smoke --only first-starts screen-picker gadgets gadget-screen` passed (89 steps).
- **Merged with the museum's screen** (task `museum-screen`): the loop calls `museum_tick()` right after the session
  note's named poke. The museum's own pokes (its catalogue or sounds ready, a piece played out) come once each, only
  while the museum is being made or played, so they cannot keep an idle menu awake; they use the plain "a change" name.
- **Merged with the rank's story** (task `rank-screen`): the loop's poke for a replay's rank story, told on a thread,
  is named "a rank story", so an idle window it woke would say so. It comes once a story, only after a credit.
- **Two more timed steps, come in with other tasks after the list above was made** (the gate, 2026-12-24):
  - **`gadget-screen`, its frame times** (`selftest_gadget_screen.cpp`). It failed on a PC at 100%: "mean frame 25.57
    ms without it, 41.97 ms with it". The plain game alone had already missed its 16.66 ms there, so the clock could
    not tell what the dashboard cost. Before, it measured 300 frames without the dashboard, then 300 with it, and
    wanted the two means within 1 ms. Now:
    - It measures in short turns, one without the dashboard, then one with it: 60 board frames each, the first 10
      after each switch left out (a window opened or closed). Seven pairs make a set. A busy spell of the computer then
      weighs on both sides of a pair alike. It is judged by the middle pair's difference, which must be under 1 ms, as
      in `clip-pace`.
    - That holds only where the plain game kept the board's pace: its middle turn at most 1 ms over the board's frame.
      Where it did not, the computer was too busy to tell anything by the clock, and the set is measured again, three
      sets at most. A dashboard of the program's own cannot slow the turns without it.
    - If the plain game kept its pace in no set, the step judges by what the dashboard asks of the processor: its
      drawing's time on the loop's thread (`thread_cpu_ns`, now read around each drawing while the self-test measures:
      `App::gadget_draw_cpu_ns_`), summed over the turns with it, a board frame. That must be at most a quarter of the
      board's frame (4.17 ms), which leaves the board its own. A busy computer changes that time little. It was 1.00 ms
      a frame here.
      - Only tried on the Mac (`CLOCK_THREAD_CPUTIME_ID`). On x64 Windows `thread_cpu_ns` counts the thread's cycles
        (`QueryThreadCycleTime`). On Windows without a time-stamp counter (ARM) it falls back to the wall clock, where
        this reading is the drawing's whole time. Linux and Windows are untried.
    - The note gives every set, every pair's two means, the middle pair's cost, whether the plain game kept its pace,
      and the drawing's processor time. The vsync cases are measured once, as before, and only reported.
  - **`blk-state-exact`, `pink-state-exact` and `state-exact`** (`selftest_blk.cpp`, `selftest_pink.cpp`,
    `selftest_states.cpp`). The gate saw "loaded back to frame 0". After Enter on the slot to load, the step read the
    board's frame at the next loop, loaded or not. It now waits for play to come back, or for a failed load
    (`state_error`). That wait has a limit of 3000 loops, only against never. The board's frame is read in the same
    loop that sees play come back. The load is made at the end of a loop, so that loop has run no frame yet and the
    frame read is the state's. The saves' wait for play to come back went from 30 loops to 3000, for the same reason.
    `state-exact`'s file is also being changed by another task (`state-slots`); only those two waits changed in it.
- **Each, broken on purpose, run, and put back** (on the Mac, `ibara smoke --only`):
  - The dashboard's drawing made to spin 15 ms of the processor each time: `gadget-screen` failed by the clock, "it
    cost the board's frames 4.60 ms in the middle pair (less than 1 wanted); the plain game kept the board's pace".
  - The same, with the test that the plain game kept its pace forced false: three sets measured, then it failed by the
    processor, "its drawing took 15.45 ms of the processor a board frame ... at most 4.17". (In the third set the clock
    said 0.99 ms: a 15 ms drawing can still fit in a board frame, so the clock alone does not always see it.)
  - The other way round: that test forced false with nothing broken. The step passed by the processor, 0.93 ms a board
    frame, so the fallback does not fail a sound dashboard.
  - `load_state` doing nothing under the self-test: `blk-state-exact` and `pink-state-exact` both failed, "loaded
    back to frame 0 ... DIFFERENT", once their wait ran out.
- **Under load, with these changes: 2 of 2 rounds passed.** Each round ran `first-starts`, `gadget-screen`, `blk` and
  `pink` (with `base`) through `ibara smoke --only`, beside 2 processes spinning at the same priority
  (`local/loaded.py 2 2 ...`). Five other sessions were running their own checks on this Mac at the same time, so its
  cores were busy without the spinners.
  - `gadget-screen` needed one set each round: the middle pair cost -0.00 and 0.12 ms, and the plain game's middle
    turn was 16.80 and 16.93 ms.
  - `state-exact`, `blk-state-exact` and `pink-state-exact` each loaded back to the same frame.
  - `idle-redraw` and `idle-stick-still` drew 0 frames.
  - **A correction to the ten rounds above:** from 20:16 on 2026-12-23, 8 of the 10 spinners of `local/loaded.py`
    were stopped from outside, because this Mac was shared (a load of 25 on 10 cores). From then on the rounds ran
    beside 2 spinners and the other tasks' real work, not beside 10.
- **Merged with Practice** (task `practice-screen`): the loop's poke when practice changes something shown
  (`practice_tick`) is named "practice".
- **After review (2026-12-24, on Windows, this PC: 16 logical cores, MSVC):**
  - **`idle-stick-still` is measured again when woken from outside**, as `idle-redraw` is. One event from the PC that
    shows something (the window exposed or focused, which cannot be waited for) in its three seconds pokes "input",
    and under `--selftest` the loop then draws unpaced for 1.3 s. So a window whose pictures were all drawn for
    something from outside the self-test (`wake_note`'s "outside": input, a thread's result, the session note) is
    measured again, three windows at most, and the note gives each try. A picture drawn for anything else, too many
    loops, too few nudges, or too few quiet loops still fails at once. Broken on purpose (pad axis motion counted as
    input again, `event_shows`): it failed after its third try, 8,530, 8,242 and 5,749 frames drawn, each named
    "input". The tries do not keep it from failing.
  - **Under load on Windows: 20 of 20 rounds passed.** Each round was one `ibara smoke --only` run, beside one
    spinning process per logical core (16) (`local/rounds.py`, `local/rounds2.py`). Other workers' checks were running
    on the PC at the same time.
    - 10 rounds of `first-starts` beside 16 spinners at normal priority. In every round `idle-redraw` drew 0 frames on
      its first try (12 loops, 0 left out), and so did `idle-stick-still` (12 loops, 11 quiet). `state-exact` loaded
      back to the same frame and `screenshot-native` wrote its picture.
    - 10 rounds of `first-starts` and `gadgets` beside 16 spinners at above-normal priority, the same priority
      `ibara smoke` gives the groups that keep time (`BY_CLOCK` in smoke.py). Every step above passed the same way.
      `pace-by-clock` got 601 or 602 frames on its first try in every round, and "the program had the processor
      throughout" each time. Spinners at the program's own priority did not starve it here, so this PC never
      exercised the extra tries (on the Mac they were needed once, round 4 above).
    - **What woke the idle menu on the gate is still not reproduced, on Windows either.** In none of these 20 rounds,
      nor in the break runs, was the idle window woken. In `idle-redraw`'s window no event came at all. In
      `idle-stick-still`'s only the virtual pad's own came: joystick and gamepad axis motion (0x600, 0x650) and their
      update-complete events (0x608, 0x65a), each ignored (`event_shows`). The causes this task handles (a
      thread's result late, a note, the PC's device and screen events, a restless stick) are what can wake it. If the
      gate wakes it again, the step names what did and, if that came from outside, measures again.
  - **Each wait changed to `stage_waited`, broken on purpose on Windows** (`ibara smoke --only`; each break was
    removed before the rounds above):
    - The ROM set check's result never collected (`collect_check` doing nothing under the self-test):
      - `blk-wrong-set` and `pink-wrong-set` failed: "NOT checked, headline "" (does NOT name both games)".
      - The switch back to Ibara in `blk` and `pink` never came. Their starts were stopped by their limit (240 s of
        the main thread's CPU: the loop does not sleep under `--selftest`), and `blk-data-separate` and
        `pink-data-separate` failed with "the starts ended before this step".
      - The same, only in `select`'s and `loudness`'s starts (phases 26 to 29): `start-args-bad-set-said` failed ("a
        good set chosen there, the card is NOT ready"). `title-games-entry` failed: its switches to Black Label and Pink
        Sweets were not reached, and Quit was not reached. `game-volume-trim` failed ("over to Ibara (NOT REACHED)").
        The list above said `cards-even` for the switch in `select`; it is `title-games-entry`'s, corrected there.
    - `start-args-open-select` waits for the guide (`Page::kWelcome`), with 120 s against never. The guide opens from
      `Ui::enter_game`, not after a check on a thread (the comment's "the set checked on a thread" is loose). Broken
      on purpose (the guide not opened in that start): it failed, "its guide did NOT open, its title menu did NOT
      follow". With only the check broken it passed, as it should.
    - The art never cut in the no-set start, `zip`'s and `loudness`'s starts (`art_job_` not started):
      `first-run-romset` failed ("one of steps that do NOT name it"). `zip-in-zip` passed: its wait for the art is
      only so that its pages are pictured with it, and the step checks the zips, not the art. Broken where it looks
      (a set holding one zip not opened as the zip inside it, `romset.cpp`): `zip-in-zip` failed, every wrapped set
      "NOT accepted, NOT remembered as the outer path, the inner zip NOT named".
    - The menus' sounds 40 dB down (`apply_gains`, the ui stream's gain × 0.01): `menu-sound-level` failed, "move
      53.9 dB under (NOT 3 to 18)" and the like for all six. (The same run's `setting-persists` failed too: it reads
      that gain.)
    - Loading a state doing nothing under the self-test (`load_state`): `state-exact`, `blk-state-exact` and `pink-state-exact`
      all failed, "loaded back to frame 0 ... DIFFERENT".
## Saving over a file held for a moment (the `file-replace` task, 2026-12-24)

Every save of the program's own files writes `x.new` (or `x.tmp`, `x.part`) beside the file and renames it over the old
one. On Windows that rename (`MoveFileExW`, replacing, which is also what MSVC's `std::filesystem::rename` calls) is
refused while another program holds either file open without delete sharing, as a virus scanner, the search indexer or a
sync tool does for a moment after a file is written: access denied with the old file held, a sharing violation with the
new one held (a lock violation with a range locked). Nothing tried again, so the save was lost and the `.new` file left
behind. On macOS and Linux an open file never stops a rename.

- **The gate's failure of 2026-12-24.** `practice-rank-offer` said "the second update read the replays again" for Ibara
  and Pink Sweets. Its check took one message for three faults: `update_rank_file` returning an error (which it does when
  `RankFile::save` fails to rename), the file holding other than both replays, or a replay read again. The second update
  saves practice-ranks.txt again milliseconds after the first one renamed it into place, the moment a scanner looks at a
  new file. SUSPECTED, NOT PROVEN that this was the save refused: the step now says which of the three it was and prints
  the error. The other ways to the same message (the rank file not opened for reading, so every replay read again) are
  told apart by the count of replays and of times `stop` was asked.
- **`replace_file`** (`app/src/file_replace.h`): the rename; on Windows, while it is refused with access denied or a
  sharing or lock violation, tried again every 10 ms (a hold that ends is noticed within one step) until it goes
  through or `kReplaceWait` (500 ms) has passed, then the last error as before. The old file stays whole (a rename
  replaces whole or not at all); on failure the new file is removed (unless the other program holds that one for good,
  when Windows does not let it go). Access denied with a folder or a read-only file in the old file's place is given up
  on at once (`GetFileAttributesW`). A file still refused when the 500 ms run out is remembered (for the program's run,
  shared by every thread): later saves of it try once and fail at once, until one goes through, which forgets it. So a
  refusal that never ends (another lack of rights, a hold for good) costs 500 ms once, not on every save: the EEPROM is
  saved every 300 frames (`App::step`) and not marked saved on failure, which would otherwise stall play half a second
  every five seconds (the review's finding). Sixteen places use it, a line each: settings, EEPROM, states, replays (and pictures), the board's own files,
  ghosts, rank stories and marks, practice-ranks.txt, achievement records, score pace, replay moments, the bullet still,
  clips, the art and museum caches.
- **Left alone**, as they do not replace a file: the old EEPROM moved into its game's folder (`carry_over_legacy_saves`,
  which copies when the rename fails), a damaged shared-runs file set aside (refused and said so), and the run log's
  last start renamed to the old one after that one is removed (a hold there loses the last start's log, not a save;
  `replace_file` would remove the log on failure, so it is not for that place).
- **Who waits on the loop's thread.** Only while a file is held, and no longer than the hold (a hold for good: 500 ms,
  a stall of about 30 frames, then the error as before; once per file, not again until a save of it goes through). On the loop's thread: the settings (`App::save_settings_now`),
  the EEPROM (`App::save_eeprom_now`, `import_scores`, `export_scores`), the replay at a credit's end with its picture,
  rank story and marks (`App::finish_credit`), the achievement records (`Achievements::report`), the score pace's best
  (`ScorePace::end`), the bullet still (`App::save_still`). On threads of their own: states, practice-ranks.txt, the
  rank page's story and marks, ghosts, replay moments, clips, the art and museum caches. The board's file functions are
  not called by the program yet.
- **The step** `file-replace-held` (the group `file-replace`, no ROM set read): a hold is `CreateFileW` for reading,
  sharing read and write but not delete. On Windows a plain `std::filesystem::rename` is refused with the old file held
  and with the new one held (the step fails if not: the hold would not be what it says); `RankFile::save` with the old
  file held for 100 ms comes through (and took at least 50 ms: it waited); `replace_file` with the new file held for
  100 ms comes through at a later try; with nothing held it comes through (its tries told: a scanner may look at the new file); the old file held for good: the save's error
  after 450 ms to 1.5 s, the old file whole, no `.new` left; saved again still held, the error within 250 ms, the file
  whole; let go, the save comes through, and one held for 100 ms after that waits again (at least 50 ms); the old file
  read-only, the error within 250 ms, the file whole. Elsewhere a hold is an open descriptor, which holds nothing back,
  and the save that cannot be done is one over a folder in the file's place (its error at once, twice, the folder
  whole, no `.new` left; the folder taken away, the save comes through). Tried on the Mac only (Apple Clang): the
  Windows half is NOT VERIFIED here; the gate's Windows run is its first.
- **`replay-screen-bar` on a starved gate (2026-12-24).** Ibara's bar was still up 12.4 s after the last touch while
  that group ran at 25 board frames a second (Black Label's and Pink Sweets' at 60). Under the self-test `ui_now` counts
  the loop's turns, 60 to a second, so the bar's 3 s and 0.35 s of fading took longer than the step's 12 s of the wall
  clock. Nothing there saves a file. The step now waits by the bar's own clock (6 s of it at most, 90 s of the wall's
  against a hang) and asks it gone within 4 s of it.
- **`light-frame` on a starved gate (2026-12-24).** The system clock's turn about: `wait_until` over 1 ms late in 29
  of 90 waits, `SDL_DelayPrecise` in 18 (a fifth: under the quarter that marks the computer too busy), held against a
  slack of 4. Two such counts differ by chance by about the square root of their sum (about 7 here), so the slack is now
  twice that, at least 4 as before: 14 for that run; on a quiet computer (a few late each) still 4, and 10 late against
  2 still fails. Nothing of the pacer changed, nor anything this task changed: no file is saved in those waits.

## Challenges (the `challenge-files` task, 2026-12-24)

- **The file** (`challenge.h`, `.rgchallenge`, at most 8 KB of UTF-8): a comment line, then `key = value` lines in
  TOML's own spelling (`challenge = 1`, the format; `game`; `name`, at most 40 code points; `text`, at most 120;
  `stage`, `boss`; the start's numbers the game has: `ship`, `custom`, `lives`, `bombs`, `power`, `options`,
  `option_type`, `medal`, `shield`, `rank` as six hex digits; `goal` = `boss`, `stage` or `score`; `rules`, a list of
  `"score N"`, `"time S"`, `"no-bombs"`, `"no-miss"`, `"same-ship"`, `"same-shot"`), and `check`: the first 16 hex
  digits of the SHA-256 of the lines as the program writes them (the canonical body, without comments). It holds no
  game data and nothing of the player's (no name, path, date or machine). Saved in `{data}/<game>/challenges/`, named
  `<game>-<the name's letters>-<the check's first 8>.rgchallenge`.
- **Read as a stranger's**: every line is read on its own (a comment, a space, the order of lines may change; those
  read as the same challenge); any key twice, any key or rule unknown, a value of the wrong kind or out of the game's
  own range (`practice.h`'s limits, the rank's ceiling), a key the game has not (`option_type` in Black Label), a
  format above 1 or a check that does not match is refused in words naming what (the quoted part through
  `challenge_shown`: control characters and bidirectional marks dropped, cut to 32 code points). Name and text are
  shown only through `challenge_shown` (control and bidi characters dropped, cut to size with an ellipsis) in the
  shipped faces. A file for another game the program knows says to choose that game first. The group damages one
  file a thousand ways (bytes flipped, cut, lines swapped or doubled, values changed; seeded): each read either refuses
  it in words or reads the very same challenge (same check); none reads as another.
- **The judge** (`challenge_judge.h`) reads only what `MomentWatch` reads (replay_seek.h) and the player block: a bomb
  (Pink Sweets: a full shield let go), a life lost, a game over, the boss's end (a core worth 100000 or more: a stage
  boss, not Pink Sweets' mid-boss), the next stage's counter, the score, the ship and option type, and the frames since
  the start (`time`, counted in board frames from the start's frame, 60.024 a second). It decides the frame it is
  done or failed, and the end page opens at once over the frozen game.
  GUESS: the last stage's goal is the credit's end with no game over first (its ending), not checked on a board.
- **Option type** is not part of the proof's start check: options are items the game gives after the start, picked up
  by its own code, and the self-test's first run read type 5 in the player block at the start's frame for a chosen 0.
  `same-shot` fails when, with options out and the ship in play, the player block's type is not the one chosen.
- **The proof**: the try's replay is kept as any credit's, and beside it `<replay>.challenge` (`proof = 1`, the start's
  frame, the verdict: done or failed, why, frame, frames played, score; the replay's fingerprint, `replay_check.h`;
  and the challenge's own text). Checking it plays the replay again from power-on on a board of its own (a worker,
  the recompiler when the setting says so, the progress shown, stopped with the page's other workers): the
  challenge's board is the same everywhere (the factory EEPROM, the clock at 2026-12-18 12:00:00, a Friday by the
  chip's count of 6, `CpuTiming::cache`), not the player's own, so a proof made on one PC plays the same on another.
  It holds only if the replay is the one fingerprinted; it writes nothing after the start's frame + 1 (a write in
  play proves nothing); the start is made again for the challenge on that board (`practice_start`, a stage start's
  seconds or a boss start's 20–40 s more) and the replay matches it: the same clock, EEPROM and CPU timing, the same
  writes up to the start's frame + 1, the same frame taken over at, and work RAM's CRC there the same (so a score, the
  time without harm or the settings changed before the start are refused, even with the proof's fingerprint signed
  again); the start reads as the challenge sets it; and the judge decides the same at the same frame.
- **Typing** a name or line is from the keyboard (SDL text input, on only while a box is open); a pad alone leaves
  the name made from the place and the first rule ("Stage 1 boss, no bombs") and the line empty.
- **A file dropped on the window** with a game loaded is a challenge only if it is named `.rgchallenge` or its
  first 4 KB start like one (`challenge = ...` the first key); any other file (a ROM set's zip) is left alone. One
  kept opens the Practice page on it, except in play, in the first-start guide or on the maker's page: there it is
  kept with a toast and nothing is left. One refused is said on the Practice page if that is open, else in a toast.
- **The plate in play** (a challenge's): wide, as wide as the room left of the game at most (the name cut with
  "..." in the game's face, the hint's parts after the first left out as they stop fitting), one line each as the
  gadgets below it expect; upright, in the marks' strip, the name on a line of its own cut with an ellipsis.
- **Pink Sweets' shield in the self-test**: it fills while the shot is let go, and the shot pressed on a full shield
  sets it off (counted as a bomb). A ship coming back after a life lost comes back with it full, so a held shot then
  sets it off; the group starts its tries with the shield empty and the shot held, and sets the boss's health low
  120 frames after it opens (again if a phase gives it more) so the boss goes before the ship is hit.
- **The self-test**: `challenges`, `challenges-blk`, `challenges-pink` (one game each, about 120–160 s here, a slow
  Linux box): the file written and read back, 16 made-up files refused each for its reason in both languages, the
  thousand damaged files, a challenge made on the page and saved, a file dropped on the window and shown, one done
  (every rule kept), each rule broken in turn (time, bomb or shield, life lost, option type or ship), the stage 1 boss
  beaten (done, and failed short of a score), the proof checked from the end page, an input changed (refused by its
  fingerprint), the verdict edited (refused), a write in play (refused); the pages' copy in both languages, wide and
  upright. Tried here on Linux (GCC 13) only; the file and folder code is portable C++17 (`std::filesystem`, UTF-8
  paths through `path_from_utf8`), the drop and the open dialog are SDL's.
- **Merged onto light-frame (2026-12-24, on the owner's Mac).** In the loop, a decided challenge stops the frames as
  before, and run-ahead is counted as light-frame's own part. `challenges`, `challenges-blk`, `challenges-pink` and
  `pace` pass here. `light-frame` fails here with 31 heap allocations outside the board a frame (13 in the
  picture's upload, 12 in the filters, 6 in the present, by `ROSEGARDEN_MEASURE_FRAME`'s parts: SDL's Metal
  renderer, through the program's own `operator new`, which on macOS counts the system's C++ too), and it fails
  the same way (31.06 / 31.14 / 31.07) for HEAD built alone from `git archive` with none of this change. So this Mac
  fails it either way, and none of those allocations comes from the challenge code. NOT VERIFIED here: the step on
  Windows and Linux, which the gate runs.
- **Merged onto file-replace and the named pokes (2026-12-24, on the owner's Mac).** The loop's `challenge_tick` wakes
  the drawing as `poke("a challenge")`, beside the others' reasons. The challenge files are written in place (no
  `.new` renamed over them), so `replace_file` has nothing to do there. `challenges`, `challenges-blk`,
  `challenges-pink`, `practice`, `practice-screen`, `replay-screen` and `file-replace` pass here; `light-frame` fails
  as above, with the same 31.06 / 31.56 / 31.07 allocations a frame in SDL's Metal upload, filters and present.
### The renderer's own allocations, on the Mac (the `light-on-mac` task, 2026-12-24)

On the owner's Mac (Apple Silicon, Apple Clang, SDL's Metal renderer) `light-frame` failed in all three games with
"heap allocations outside the board 31.12 a frame (limit 2)": the counting `operator new` also sees the C++ of SDL's
Metal driver and of the system under it. Every wrapper of `render_count.h` (and `SDL_UnlockTexture`,
`SDL_FlushRenderer`, `SDL_RenderPresent`, wrapped without a count) now marks the thread as inside the renderer while
the call runs; `operator new` counts what is made there apart (`renderer_allocs`), and on Apple only
(`kRendererAllocs`, loop_cost.h) that share is left out of the program's own. The program's own stay held to 2 a
frame outside the board, on every system; the step names the part with the most.

- **Measured on the Mac**, the counted stretch at 1920 x 1080: the renderer's own 31.00 / 30.82 / 31.00 a frame
  (Ibara / Black Label / Pink Sweets), all of them inside its calls: 13.0 in the picture's upload, 12.0 in the
  screen's part (its drawing calls and render targets set), 6.0 in present. The program's own outside the board
  0.06 / 0.21 / 0.07 (gadgets read 0.05, achievements 0.16 the most in a part). The step passes.
- **A `std::string` made with `new` each frame in the screen's part** (put in and taken out again): 2.06 / 2.21 /
  2.07 a frame, "most in a part: screen, side art, filters 2.00", and the step fails in all three. Clang removed the
  object's own allocation (a new-expression may be elided) until its address was stored; then it is two (the
  object and its 64-letter buffer).
- **Not caught**: a single allocation a frame (a `std::string` on the stack with a long text, the buffer alone):
  1.06 / 1.21 / 1.07 a frame, the screen's part 1.00, under the limit of 2. The step reports it, part named, but
  passes, on every system, as before this task. A tighter hold (at most 1, or a part allocating in most frames) is
  left to the owner.
- **Every other group on the Mac**, with this tree (the final one, the deliberate allocation taken out), by
  `uv run ibara smoke --only` in four runs that together name all 73 groups of `app/selftest-groups.txt`: base,
  blk, pink, input-delay, pace, gadgets, gadget-screen and light-frame (32 steps); practice to release, the 17
  groups needing nothing (134 steps); engine-fallback to blk-ach, 20 groups (58 steps); session-ibara to
  replay-screen-pink, 29 groups (222 steps). Each run printed PASS; no step failed on the Mac, so nothing else was
  mended here. These are smoke runs on this Mac, not the gate's (which runs on Windows and Linux).

## The ghost on the screen (the `ghost-screen` task, 2026-12-23)

- **What the picture shows, and when.** Measured with a watcher on the blitter (`Cv1kBlitter::Watcher`, which only
  reads) in all three games, the ship flying and moving: the picture after board frame N (`Machine::screen()`) holds
  the draws the blitter made during frame N − 1, and those draws place the ship where work RAM had it after frame
  N − 2. So the ghost painted on that picture is the follower's word after frame N − 2, and what it goes under is
  frame N − 1's draws. With run-ahead of n frames the picture is n frames on, and so are both.
- **The ship's pictures.** A draw onto the screen has the screen's clip (320 wide and a 32-pixel margin round it); the
  ship is the one thing drawn from Ibara's and Black Label's video RAM x 1792–2047, y 0–255, and Pink Sweets' x 0–255,
  y 3584–3839 (the museum's rectangles). Its blended draws from there are its shadow (left out). The ship is one draw
  or two (the animation splits it differently each frame: 40 x 32 whole, or 8 + 32, or 24 + 16), the straight picture
  at source x 2016 (224 in Pink Sweets), the column moving as it banks; the box of its draws round its place is the
  same for every straight frame. The ghost's shape is cut from the present credit's own ship once it has flown
  straight (its across unchanged) for 8 frames: the game's own art from the player's set, nothing kept in the program.
  It is painted pale: a light outline (alpha 200) over a faint body (alpha 92) whose light follows the ship's own
  shading, and a thin dark rim (alpha 120) just outside the outline so it reads on Pink Sweets' light grey ground too;
  gold-edged while the ghost's bomb goes off; fainter coming back after a hit.
- **The order of the draws** (Ibara, frame 2689 of a credit; the others alike): work drawn off the screen, the sea's
  light (lines 324 and 352 wide, blended), the ship's shadow, the ground's layers (tiles 32 x 32 in runs of about a
  hundred; Pink Sweets: strips 32 wide and 32 to 256 long), then the things on it: enemies, items and effects before
  the ship, then the ship, then the enemies' bullets (Ibara's pink needles and rings, Pink Sweets' blue ones), the
  shots and the score. Bullets are drawn after the ship, so "under the ship's own draw" would put the ghost over every
  enemy and much else: it goes above the ground and under every draw that is not ground, pixel by pixel (a draw's
  transparent pixels, its pen without the opaque bit, do not hide it).
- GUESS: **what is ground.** A draw at least 160 wide (the sea's light), or a tile 32 wide and 32 or more long in a run
  of a dozen or more such tiles one after another (no ship draw among them). Everything else, the many small blended
  sparks of Pink Sweets included, hides the ghost; Black Label's runs of 32 x 1 blended lines (some effect drawn as
  lines) are not tiles and hide it too. The rule was read from one frame of stage 1 of each game; another stage may
  draw its ground otherwise (then the ghost goes under it: never over a bullet, at worst hidden).
- **Not the board's.** The watcher is set only around the frames the picture comes from (and run-ahead's), reads the
  draw's parameters and nothing else, and the paint goes into a copy of the picture the program shows: screenshots,
  states and replays keep the board's own picture.
- **A pixel off.** A track keeps the ship's place in whole pixels, cut down (the engine's `whole`); the game draws
  the ship from its 16.16 place, so standing still at one place it is drawn 16 rows above the whole place and at
  another 15 (Ibara: up 66 at 15, up 118 at 16; Black Label: up 96 at 16), as the dropped fraction lies, and while it
  flies in at a stage's start the two come about as often (54 and 66 of 120 frames). The ghost's fraction is not in
  its file, so no one offset puts it on the game's own drawing in every frame: the view counts the offset only in
  frames where the ship stands still (3 frames unchanged, up to 600 of them) and takes the commonest; the ghost of
  the very same run then stands on its ship or a pixel from it, never further (the self-test's live credit, 600
  frames shown, exact and a pixel off: Ibara 147 and 453, Black Label 600 and 0, Pink Sweets 490 and 110; counting
  every frame after the cut instead gave Ibara 57 and 543, Black Label 0 and 600).
- **Made behind the menus.** Save as a ghost of a replay with no track beside it makes one on a board of its own
  (3.5 to 7 s here for a credit of some 2,600 frames); the save dialog opens only while the player is still on the
  replays page with no other picker, else they are told it is made (the track stays beside its replay, so the next
  Save as a ghost asks at once). A best run whose track cannot be made is said ("Can't use this ghost: ..."), Settings
  says "My best run (can't be used)", and it is not tried again at each board start.
- **Its key.** The replays page's X / Shift+Enter is the rank's story's (merged first), so Save as a ghost is the
  page's RB / E (left and right, and LB / Q, still go a page at a time). Five keys leave the line's right a lane of
  some 380 px; a note too long for two lines there takes three (`Ui::draw_keys`), so the longest ("Can't save the
  ghost: the replay plays differently here, ...") is read whole rather than cut.
- **Phases 96 to 98.** The rank screen's starts took 84 to 86 at the same time, and practice's later 93 to 95 (this
  group's first numbers); two groups on the same numbers run each other's steps (the ghost start ended at its own step
  32 of 94). A practice credit races no ghost (`App::ghost_on`): it starts mid-game from a state of its own.
- **Slowdown and the two buffers.** The ghost's mask was first the raw draws of the frame before; after a frame in
  which the game ran no list (slowdown) that was empty and the whole ghost went over bullets. Seen by the
  `ghost-screen-bullets-*` steps, which hold the paint against the bullets' finder (bullets.h, by work RAM's pool and
  the buffer shown): with the mask emptied after a frame of no list, Ibara's B replay had the ghost over bullets in 4
  frames (90 to 161 pixels each). `GhostView` now keeps each list's draws with the buffer it drew (the screen clip's
  corner), a list of fewer than 32 draws added to its buffer's (as bullets.cpp's `kFullList`), and masks with the
  buffer the board scrolls to: B's replays hold 13 (Ibara), 5 (Black Label) and 0 (Pink Sweets) frames after a frame
  of no list with the ghost shown, and the ghost is over no bullet in any frame (965, 1196 and 898 bullets in its box).
- **Upright gadgets.** Racing a ghost keeps the marks' strip for the whole of play (`App::marks_shown`): otherwise
  the gadgets above the game are planned again for the five seconds of each line and spring back.
- **Where it sits in the program.** A watcher around each board frame the picture comes from (`App::run_frame`) and
  around run-ahead's frames; the follower and the view after each frame; the paint in `update_picture`, into a copy.
  The line at each mark is a plate among the play marks (gold ahead, violet behind, pale rose level) for five
  seconds. A ghost chosen in the middle of a credit joins at its next stage's start (the follower starts again), and
  the player is told so. Each plain credit's own track is made as it is played (`GhostRecorder` from power-on, the
  board not a replay's nor a state's) and written beside its replay, so "My best run" needs no board run unless the
  file is missing or not of that replay (then a `GhostJob` makes it behind the menus).
- **The self-test (`ghost-screen`, `-blk`, `-pink`).** Before each start three boards on worker threads: A (the
  achievements' presses from a coin 10 frames after the program's hold behind the menus, continued) to 2,400 frames
  past its first boss's coming, its track written; B (the same 23 frames later) to 900 past its own, as a replay; C,
  B's replay followed against A's track. In the start: a damaged copy of A's file dropped (refused: "Can't use this
  ghost: the ghost file is damaged"), A's file chosen on the Ghost row; a live credit that is A again, with its own
  ghost; B's replay watched with it to its first boss's coming (Ibara: frame 7065, "Stage 1 boss 1 / 0.1 s ahead
  −530 points"; the two credits reach the boss within a frame of each other: the stage scrolls by time), every frame
  against C; the CRCs of both against A's and B's boards without a ghost; the replays page's Save as a ghost and My
  best run. The groups took 78 s (Ibara), 67 s (Black Label) and 51 s (Pink Sweets) on the Mac, three at once.
- **`light-frame`'s paced stretch on a busy gate.** One Windows gate run of the whole self-test failed `light-frame`
  only in its 1.5 s paced stretch, for all three games alike: 80 / 93 / 89 board frames of about 90, in 66 / 90 / 77
  loops, 17 / 21 / 17 waits slept (at least 30 wanted). In the same run `SDL_DelayPrecise` woke more than 1 ms
  late in 16 waits of 90. The loops came late, behind the board's clock, so they had no wait left to sleep. The ghost
  is not in that loop when off: its watcher and view return at once, the credit's own track reads a few values a frame,
  and the picture's upload is the same call as before. On the Mac the same tree slept 84 / 84 / 88 waits in 85 to
  89 loops. So the stretch is now measured again when the board fell behind the clock by more than a twentieth, three
  tries at most; the note names the tries before. A loop that spins or never sleeps still fails every try. Two
  things were tried only on the Mac: the retry, and the claim that the Mac's 31 heap allocations a frame outside the
  board come from the renderer. Those 31 are in the picture's upload (13), the screen (12) and the present (6): that
  is Metal's own C++ on the loop's thread, not this change, and Windows counts 0.1 to 0.6 there.
- **`input-delay` on a busy gate.** After the merge with challenge-files, one Windows gate run of the whole self-test
  failed `input-delay-measured` on two rows: "refreshes learnt" (p95 47.8 ms against 45.9) and run-ahead (p95 60.6
  against 50.0). Those rows' "read" was 13.5 and 14.3 ms, against 7.5 to 9.7 in the others of the same run, and the
  "before" rows (the old path) were as scattered (60 Hz vsync 24.4 ms mean). The section of the `light-frame` task
  above notes this group's p95 moving from 26.8 to 46.4 ms over four runs of one tree. With the ghost off, nothing of
  it is on these rows' path: the ghost's calls in `run_ahead_now` are skipped, `ghost_paint` returns at once, and the
  credit's own track reads a few values a frame. The same tree, `input-delay` alone on the Mac: every row within its
  limits (refreshes learnt p95 27.1, run-ahead mean 18.8 and p95 38.5). Windows was not run again from here.
- **Phases 104 to 106.** challenge-files took 99 to 101, so this group moved past them (it had 101 to 103).
- **`gadget-screen`'s pause on a busy Mac.** One gate run of the whole self-test on the Mac failed "pinkswts paused:
  drawn 1 times in 30 loops paused". The speed gadget's pace turns to "--.--" 250 ms after the last board frame by
  the clock (`gadgets.cpp`), and that change is drawn once; the count began 30 loops after the pause menu came, and
  under the self-test a loop that draws does not rest, so the 30 loops could pass inside the quarter second. The
  count now also waits until 0.4 s after the pause menu came (`selftest_gadget_screen.cpp`). Afterwards the group
  passed alone on the Mac (all three games 0 draws paused). Windows and Linux are untried.
## A press as soon as before (the `delay-kept` task, 2026-12-24)

The task's numbers came from a small Linux computer (x86-64): after `light-frame` (7bd6174) the group `input-delay`
was later than before it (0569fac) by about 3 ms at 60 Hz with the refreshes learnt and about 1 ms at 60 Hz with the
display's clock. This work was done on **the owner's Mac (Apple Silicon, macOS, Apple Clang)**; the Linux computer was
not reachable from here, so every number below is the Mac's. Linux's own numbers are left to the gate's runs there.

**What the steps go through.** Every row of `input-delay-measured` runs on the made-up clock (`SimClock`), whose
`wait_until` only moves its time on: none of them calls `SystemClock::wait_until`, so light-frame's new sleeps (long
sleep, then short ones) do not touch them. Of light-frame's pacing changes they meet only:

- *`Pacer::plan` with no frame due* (the learnt row until a refresh is learnt): it now sleeps once to the frame's
  moment and runs it there. Before, it looked every millisecond and ran it at the first look past its moment. The read
  is at the same moment, or earlier by one idle loop's work: that adds no delay.
- *The loop's work*: with SDL's software renderer (the Linux computer's, under its offscreen driver), the kept screen
  (`play_canvas.*`) switches render targets (ground, side, canvas) and SDL runs its queue of drawing at every switch
  (`SDL_SetRenderTarget` calls `FlushRenderCommands`). So the changed panels are drawn in `render()`, before the
  picture is handed over. Before, all of the drawing ran in the present, after the hand-over. On the Mac, under the
  offscreen driver and software renderer, in the known-clock row, a present's median went from 4.48 to 1.28 ms and a
  loop's work (read to hand-over) from 2.13 to 3.85 ms. The lead counts the work at nearly its most (the third longest
  of two seconds) and the present at its median. So since light-frame the drawing counts at its slowest picture of two
  seconds, where before it counted at its usual time (inside the present's median). The known-clock row goes through
  nothing else of light-frame's. GUESS: this is the Linux computer's 1 ms there (a slower computer drawing in software,
  whose slowest picture is further from its usual one). On the Mac it shows as 0.26 ms of lead: replayed over the same
  loops of light-frame's known-clock rows (offscreen, software, second round below, 2085 loops), the lead as it was
  averages 3.48 ms and the lead counted as before (below) 3.22 ms, with no loop overrunning either. NOT VERIFIED on
  Linux.

**What did it in the learnt row: slow presents taken for waits.** With no display clock, `Pacer::done` learnt a
refresh from a present that "waited": one whose whole time was 0.5 ms over the median (any over 0.5 ms before ten were
known). It then took the present's return as a refresh. A software renderer's present is slow by its own drawing, by
an amount that varies, so the refresh learnt moved to arbitrary moments. In the Mac's runs below (offscreen, software),
the refresh the learnt row planned for moved 5 to 50 times in its 4 s, 0.6 to 2.8 ms off the display's on average
(light-frame's tree), and 9 to 45 times, 0.2 to 4.4 ms off (the tree before). A refresh learnt early by x makes every
loop aim x ms early. One learnt late puts a picture handed between the real refresh and the false one a refresh late.
Before light-frame, the 4.2 to 8.5 ms present (all the drawing, counted in the lead) started each loop early enough
that a refresh learnt a little wrong still made it. After it, the present is 0.9 to 2.1 ms and the lead shorter, so the
same error costs. That is the row "later every time"; its p95 reached 44.1 ms (light-frame) and 55.7 (before) in these
runs, against a limit of 45.9.

**A player's clock** meets the same or worse. On Linux and macOS (no compositor clock) the refreshes are learnt by the
same rule from presents timed by the wall clock. A real present is also slowed by the system taking the thread away,
and Metal's took 2 to 3.5 ms by wall time on the Mac (the input-delay task above). The rule did not change with
light-frame, so a player there had it before too; what light-frame changed for a player is `wait_until`, which wakes as
close to the moment as `SDL_DelayPrecise` did (light-frame's turn-about: 3 against 5 us on Linux; in this task's
last light-frame run on the Mac 2 against 1 us, none over 1 ms late). The 1 ms margin covers both. On Windows the
refreshes come from DWM. There the rule decided only where the last picture is taken to be shown (`presented_`), and
since the first gate (below) it no longer decides even that.

**The change** (`pacing.cpp`, `Pacer::done`, `Pacer::learn`):

- A present counts as one that waited by the time it spent *off the processor*: its wall time less the loop thread's
  own time over it (`thread_cpu_ns`: `CLOCK_THREAD_CPUTIME_ID`, or the thread's cycles on Windows). A present that
  waits sleeps; one slow because it draws is on the processor all the while. On the made-up clock the difference is
  exactly the swap chain's wait. Where the system gives no thread time (Windows on ARM; Windows until the thread
  clock's rate is measured, 30 ms on a thread of its own at the loop's start, so the loop never waits for it) the whole
  time counts, as before.
- The refresh is the present's return less its own time on the processor. A swap chain's present waits after its
  work, the made-up clock's before it, so this is early by the present's work at worst and never late. (Taken at the
  return, the made-up clock's refresh came late by the present's work, 0.25 ms on Metal, enough to eat a margin.)
- A refresh learnt must fall where the ones learnt already do (within 0.5 ms of a whole number of periods), or the
  next present that waits must fall with it. The first refresh also needs two that agree: the first presents of a start
  do work of their own, some of it asleep (12 ms in one run, off the processor in part).
- The lead (`Pacer::lead`) counts a loop's work in its two parts: the board's (reading the controls to the frames
  run, the run-ahead with them) at nearly its most, as before, and the drawing's (from there to the hand-over) at its
  median, as the present's drawing counted before light-frame. A slow picture of the side panel can then be a refresh
  late where light-frame's lead would have waited for it on every loop; the 1 ms margin is still on top. Pictures a
  refresh late, summed over the five runs of the second round: the known-clock row 5 of 1195 (light-frame 5 of 1190),
  144 Hz 0 and 0, run-ahead 5 and 5, offscreen; on Metal 8 of 1192 (light-frame 8), 3 (4) and 5 (8).
- Cost: two reads of the thread's clock per paced loop with frames (about a microsecond), and one more ring of 120
  numbers; nothing spins, nothing new in the menus.

Tried and dropped: (1) a probe, a frame run before its moment so that its present waits behind the last picture. Not
needed: on the made-up clock the learnt rows learn their refresh at the second loop from the waits a start makes anyway.
On a real swap chain more than one picture deep it would learn nothing. (2) A margin of 0.25 ms plus the clock's
measured wake lateness (0 on the made-up clock) in place of 1 ms. It saved 0.75 ms a press, but 2 to 4 pictures in a
hundred came a refresh late (10 of 239 at 144 Hz, 9 of 230 learnt) against 0 to 2 with 1 ms. The margin also covers a
loop's work beyond the lead's estimate, so 1 ms stays.

**Measured: before (0569fac), light-frame (7bd6174) and this, in turns**, five runs each, the group `input-delay` alone
(base, then input-delay, one data folder a run), on the Mac. **Not the task's proof:** the task asks for runs alone on
the small Linux computer. That computer cannot be reached from here, and the Mac is the owner's and in use (load
average 1.5 to 8 over these runs). So these numbers show what the change does to the steps. They cannot show that
Linux's 3 ms and 1 ms are given back; the gate's runs on Linux will, and the turn-about there is still to be done. In
the tables: the mean from a press to the picture in ms, each run in turn order, then the p95 range. "Limits" is how many
of the five runs kept every row within the step's limits (unchanged).

On the offscreen driver with the software renderer, as the Linux computer runs the self-test (for measuring only:
scratch copies of all three trees made the hidden window with an external graphics context, the one property the
offscreen driver needs on a Mac, where it has no EGL). This is the second round, after the lead was changed. The Mac
was quiet: a board frame took 1.20 to 1.27 ms in all fifteen runs.

| row | before | light-frame | this |
| --- | --- | --- | --- |
| 60 Hz, vsync | 16.9 16.6 16.7 16.7 16.7 (p95 33.3) | 12.8 12.8 12.8 12.8 12.8 (20.3–20.4) | 12.6 12.6 12.6 12.6 12.6 (20.1–20.2) |
| 144 Hz, vsync | 17.7 18.5 17.7 17.7 17.7 (26.9–27.4) | 13.2 13.2 13.2 13.2 13.2 (18.1) | 12.8 12.6 12.6 12.6 12.6 (18.7) |
| 60 Hz, vsync, refreshes learnt | 16.7 17.2 16.2 16.5 16.5 (23.8–27.5) | 16.8 16.6 16.5 16.9 16.7 (35.8–36.2) | 13.6 14.1 14.0 14.1 14.0 (21.1–21.6) |
| 60 Hz, no vsync | 10.4 10.3 10.3 10.3 10.3 (17.9–18.1) | 10.8 10.8 10.8 10.8 10.8 (18.2–18.5) | 10.8 10.8 10.8 10.8 10.8 (18.2–18.4) |
| 60 Hz, vsync, run-ahead | 18.8 19.1 19.3 19.4 19.1 (26.7–26.8) | 16.5 16.5 16.7 16.7 16.7 (24.0–24.2) | 16.4 16.2 16.4 16.4 16.4 (23.7–23.8) |
| limits | 5 of 5 | 5 of 5 | 5 of 5 |

The runs repeat to 0.1 to 0.5 ms here, so the differences between the trees are not noise. The learnt row with this
change is 2.7 ms earlier than light-frame's and 2.6 earlier than before; its p95 is 21.5 against 36 and 25. The
known-clock row is 0.2 ms earlier than light-frame's (the lead, above) and 4.1 earlier than before. The p95 of the
144 Hz row is later than light-frame's by 0.6 ms while its mean is 0.6 earlier. Without vsync, light-frame and this
are 0.5 ms later than before, and the pacing cannot give it back. Without vsync there is no lead: the frame runs at the
board's moment and the made-up clock shows the picture at the hand-over. The panels light-frame draws before the
hand-over now count; before, they were drawn in the present, which that clock counts as free (a real display shows
the picture after the present's work either way).

The first round, before the lead was changed (the Mac busier: a board frame 1.2 to 4.7 ms, the first run of each tree
the slowest), on the same rows, averages before / light-frame / this: 19.3 / 14.3 / 13.9, 17.0 / 14.9 / 14.1,
20.0 / 19.2 / 15.5 (p95 up to 55.7 / 44.1 / 25.2), 11.1 / 12.1 / 11.6, 22.2 / 20.0 / 18.0. Limits: 3 / 5 / 5 of 5. In
this tree the learnt row's refresh never moved, 0.00 ms from the display's in all ten runs of both rounds, with no
picture a refresh late (dumps of every loop; light-frame's moved 5 to 50 times a run, 0.6 to 2.8 ms off).

On the Mac's own renderer (Metal), second round, a board frame 2.45 to 4.02 ms from run to run (all three trees alike:
2.45–4.02, 2.59–3.56, 2.54–3.73):

| row | before | light-frame | this |
| --- | --- | --- | --- |
| 60 Hz, vsync | 15.1 15.3 15.8 15.2 15.0 (p95 22.7–23.7) | 15.4 15.1 15.8 15.7 14.5 (22.2–23.8) | 15.4 15.4 15.2 15.1 15.1 (22.4–22.8) |
| 144 Hz, vsync | 15.1 18.8 17.1 16.1 15.1 (23.0–27.3) | 17.5 15.2 17.8 17.1 15.2 (25.6–27.2) | 16.5 17.1 17.5 16.7 15.6 (24.7–26.9) |
| 60 Hz, vsync, refreshes learnt | 23.4 18.6 16.6 22.0 17.7 (24.2–36.2) | 16.5 17.1 17.1 17.8 16.9 (24.2–32.0) | 17.4 16.6 16.2 17.1 16.7 (23.9–29.8) |
| 60 Hz, no vsync | 13.2 13.1 12.6 13.8 13.1 | 13.2 12.9 13.4 13.1 13.1 | 12.9 13.1 13.2 13.2 13.2 |
| 60 Hz, vsync, run-ahead | 26.3 17.6 22.2 27.1 26.0 | 19.0 22.9 20.7 25.0 24.7 | 16.7 24.6 23.7 17.3 21.4 |
| limits | 5 of 5 | 5 of 5 | 5 of 5 |

Averages, before / light-frame / this. Second round: 15.3 / 15.3 / 15.2 (60 Hz), 16.4 / 16.5 / 16.7 (144 Hz),
19.7 / 17.1 / 16.8 (learnt), 13.2 / 13.1 / 13.1 (no vsync), 23.8 / 22.4 / 20.7 (run-ahead). First round: 15.4 / 15.2 /
15.6, 17.3 / 15.8 / 16.8, 16.8 / 17.7 / 17.6, 13.0 / 13.2 / 13.4, 20.2 / 23.9 / 22.6. On Metal the trees' averages
cross from round to round and no row separates them. The 144 Hz row is the widest. There a refresh is 6.9 ms and the
lead (6.8 to 7.0 ms) is about one, so a run's mean falls near 15.2 or between 15.6 and 18.8. One tree spans 15.1 to
18.8 from run to run (before's, second round), and the trees' averages differ by 0.3 ms in the second round and 1.4 in
the first. This tree was later than light-frame's at 144 Hz in both rounds, by 1.0 and 0.2 ms. I found no path by which
the change makes that row later. On the same loops its lead is no longer than light-frame's. With a display clock the
rule of waits decided only `presented_` in these runs (light-frame's rule since the first gate, below), and on the
made-up clock it tells a wait exactly. The Mac's runs cannot settle
it either way: NOT VERIFIED. Metal's presents take 0.2 ms on the made-up clock and hardly vary, so few are taken for
waits. In this tree the learnt row learnt its refresh at the second loop, 0.0 ms from the display's, in every run.

**The step** `input-delay-learnt` (group `input-delay`): the learnt row, and one more row where one present in four
takes 2.5 ms more and one in thirteen 6 ms more by work alone (the self-test keeps the thread busy inside the
present). Each must learn a refresh by the 30th loop, within 0.5 ms of the display's, and show no more than one picture
in twenty a refresh after the one planned; the slow row is also held to the learnt row's limits and to
`input-delay-no-drop`'s count of frames. With light-frame's rule put back (a scratch build) it fails: the slow row's
refresh learnt 12.11 ms off the display's, 26.9 ms mean and p95 48.0 against 37.5 and 45.9. This tree passed it in all
twenty runs of both rounds: the slow row 12.7 to 16.1 ms mean, p95 at most 23.8.

**After the first gate** (Windows): `light-frame`'s paced check failed in all three games, 13 to 22 board frames in
the 1.5 s paced by the system's clock (at least 45 wanted), 9 to 14 loops, 6 to 9 waits slept. Its counts and the
cost outside the board (0.46 ms a picture) were as at light-frame on that PC, so the presents did not block. The pacer
cannot plan a wait longer than a refresh and a board frame, at most about 67 ms (a display mode under 20 Hz gives no
period). So the time went to the loop's other waits (a rest, as when play is paused) or to the self-test's own part,
neither of which this change touches. The same run's `gadget-screen` with vsync on took 289 ms a board frame (99%
under 791 ms), where its vsync-off cases took 16.7. NOT VERIFIED: the cause was not found from here. The one place
where this change acts on Windows, which has the compositor's clock, is where the last picture is taken to be shown
(`presented_`). There a wait the driver spends on the processor would count as no wait. So `presented_` is back to
light-frame's rule: after the return of any present slower than its median by 0.5 ms, by its whole time. Time off the
processor still decides which presents a refresh is learnt from. Cost on the made-up clock: a slow present is taken as
a picture shown a refresh later. One run on the Mac, the slow row: 15.7 ms mean, p95 33.2 (was 12.7 to 16.1 and at
most 23.8), 57 loops of two frames in 183 (was 6 in 234); every other row as before (the learnt row 14.5, p95 21.8),
every step within its limits. `light-frame` passed on the Mac in that run (91 board frames paced in 83 loops). (Put
back to the time off the processor by `delay-sure`, below: the cause was a full-screen game on that PC.)

**Left as they are** (the reviewer's points, with what each would cost):

- *A driver that spins in its wait* (one that keeps the thread on the processor until the refresh rather than
  sleeping) shows no time off the processor, so with this change it learns no refresh. It stays on the loop as it ran
  before the pacing (the frames due at once, the present waiting): for a player there it is as late as before this
  pacing was made, where the wall-time rule of the trees before learnt a refresh. A spinning wait and a present slow by
  its own drawing look alike to the thread's clock. Taking either for a wait is the rule that moved the learnt refresh
  (above), and no small rule told them apart on the made-up clock. NOT VERIFIED on such a driver: none here.
- *The present's own work counted twice on a real swap chain.* A refresh is learnt at the present's return less its
  time on the processor. Where the present works first and then waits, that is early by the present's work, and the
  lead also counts the present's median, so each press there comes later by the present's work (on the made-up clock
  here, a present's median was 0.2 ms with Metal and 0.9 ms with the software renderer). Where it waits first and
  works after, as the made-up clock does and as Metal does when the drawable it waits for comes before the drawing,
  the return is late by that work. A refresh learnt late makes pictures a whole refresh late (17 of about 237 in one
  run before the subtraction). The thread's clock gives only the sum, not which came first, so the early side stays.
  GUESS: the order of Linux's GL and Vulkan presents and of Metal's was not measured.

**light-frame's own step on the Mac** fails at 7bd6174 as with this change, on one count: heap allocations outside
the board, 31.06 a frame against 2, in all three games (the counts on Linux were 0.08 to 0.22). Nothing here changes
it. Outside the board paced, Ibara: 1.24 ms a picture at 7bd6174, 0.79 with this change (Black Label 1.49, Pink
Sweets 1.10), one run each, the Mac's speed moving from run to run (its fixed piece of work 28 to 39 us here). The
other checks pass as before: waits slept (82 of 83 loops), nothing drawn minimised, the pause menu at rest drawing 0
pictures in 8 loops in 2 s.

## The clip button (the `clip-button` task, 2026-12-23)

The program's side of the clip engine (`app_clips.cpp`; the engine, `clip.*`, as it was).

- **The button**: a system binding of its own, `clip` (Controls > System, under Screenshot): F9, and a PlayStation
  pad's touchpad pressed in. F10 was first, but the screenshot's rebinding step takes F10 as a key nothing has; an Xbox
  pad has no button free in play, so it has none (the player binds one). It works in play, under the pause menu
  and in a replay; the board does not see the key.
- **What it clips**: the seconds before the picture shown, `clip_last_seconds` over the recording (`rec_` in play; in a
  replay a full copy of the replay, as `playing_` loses its inputs while it plays). Settings > Game: Clip length 15,
  30 or 60 seconds (30 by default), Clip size Best, 25 MB or 10 MB (`[clips]` in settings.toml). The size's note says
  about how big a clip comes out (the engine's bitrate, at most 85% of the size asked for), or that the length does
  not fit the size (60 seconds in 10 MB: the engine's lowest rate is too high), before the button is pressed.
  GUESS: 10 MB is what Discord takes from an account that does not pay (its limit as last read, not checked here).
- **Catching up**: from power-on a 60-second clip of a credit an hour long would run the whole hour again. So the
  program keeps two states of the credit in memory, one every 3,600 frames (a minute), and a clip starts from the
  latest before its first frame; a state loaded is one too. A `Machine::save_state` takes 44 to 90 ms (this PC busy
  with the other groups, and the Mac): taken on the loop, as a first version did, it stood play still for three to
  five frames once a minute, and the board then caught up in a rush. So the loop never takes one: a second board on
  a thread of its own (`clip_shadow.h`, below every normal thread as the clip engine's worker) plays the same credit a
  little behind, from the buttons the player's board held each frame (and a practice credit's writes to work RAM),
  and keeps the states. The loop's part, a frame's buttons into a queue and once a minute the picture's CRC, measured
  at most 0.04 ms a frame on a quiet run; with every other group running beside it single frames took 4.2 and once
  12.2 ms (the system taking the thread away mid-measure; the mean stayed at 26 us). So `clip-button-same` holds the
  mean to 0.2 ms and the frames a state is kept at, where a state taken on the loop would show, to 8 ms; the longest
  of all frames and the board's start are reported only. A kept state let go (40 MB freed) is freed outside the lock
  the loop hands frames over under. The machine computes the same from the same inputs (as replays rely on); the picture CRC handed
  over at each state's frame is held against the second board's, and one that differs stops it, keeping the states
  it made before (none differed). It starts again when the credit does (power-on, a restart, a replay begun) and,
  after a state is loaded, from that state. The cost is a second board's CPU, about one core's tenth at 60 frames a
  second on the recompiler, and its memory: its own copy of the set, its RAM and video RAM. A clip of 15 seconds at
  10 MB from a state was made in 7 to 9 s, 3-second ones in 2 to 3.4 s, at a normal priority (the self-test's; the
  program's are at the engine's low one).
- **The ROMs**: each clip's request holds the set by value (142 MB for Ibara), and so does the second board. The
  program copies the set once as the game is loaded, behind the menus (a first version copied it on the loop at the
  first press, a stall in play), and every other copy is made from that one on a worker thread. It is the set as
  read: a state carries the flash pages the game wrote, so it is the right one to start a state or power-on from.
- **Notes**: "Saving the last N seconds as a clip" (with a pulsing dot and the engine's progress as a gold line along
  the note's foot), then "Clip saved: <file name>", or "Clip not saved." and the engine's sentence (the disk full and
  by how much, no encoder). Play goes on: the clip runs on its own thread. In play the note keeps to the room left of
  the game, over as many lines as it needs (the disk-full sentence takes three, four in Japanese) rather than over
  the playfield's foot, where the ship is; where that room is under 300 pixels at 1080p (a 4:3 window, the picture on
  its side) it stands at the foot as wide as it needs, as before.
- **The queue**: pressed while one is made, the press waits, up to three ("Clip queued (N waiting)"); a fourth is
  refused with a note. Quitting while clips are made or waiting (the window closed, Quit) leaves the program open
  until they are saved, a note saying so ("Closing once the clips are saved (N to go)"); quitting again stops at once,
  the clip being made cancelled and those waiting dropped (a first version did that at the first quit, unsaid).
- **The note beside the gadgets**: in play the note stands at the foot of the room left of the game; where the gadgets
  there reach too low for it (the four-line disk-full note in Japanese over the bombs gadget), it stands at the top
  instead, above them, when no mark over play is there; with neither room, at the foot as before.
- **The folder**: the pause menu's "Screenshots and clips" (after Controls, so the entries the other self-tests pick by
  place keep theirs but Quit to menu, now 7) opens the game's folder, which holds `screenshots/` and `clips/`, with the
  system's file manager (`SDL_OpenURL`); not under the self-test.
- **A stretch of a replay**: the replay's pause menu marks its start (and goes on playing), then its end (at least a
  second later), then saves it; a second entry forgets the marks. The marks are shown under the replay's date there.
- **The self-test**: `clip-button` (Ibara), `clip-button-blk`, `clip-button-pink`. The board is held still at the
  frame a press is planned for, so the clip's frames are known, and until the second board has a state from before
  the clip (it lags while the test fast-forwards); each clip must come from such a state, and is read back and its
  first and last
  pictures held against the board's (and nearer their own frame than the two either side). A clip's last picture
  over Ibara's sea at 10 Mbit/s measured 11.09 a channel from the board's (the clip group's frames kept under 10),
  so the limit there is 15.
- **After the merge with replay-screen and light-frame (2026-12-24, the Mac)**: replay-screen took phases 96 to 98,
  the clip-button groups' own, so each start ran both groups' steps (clip-button-pink ended early at stage 31): the
  clip-button groups are now 110 to 112 (challenge-files then took 99 to 101, the same again). The replay's pause menu has Mark clip start and Screenshots and clips before
  Stop the replay, which replay-screen picks by place: now 7. The loop's hand-over to the second board is counted
  under `LoopCost::kRecord` (0.0 allocations a frame there), the self-test's probes under `kSelftest`. light-frame on
  this Mac counts 31 heap allocations a frame outside the board, all in the picture upload (13), the screen (12) and
  present (6): GUESS Metal's driver below SDL's renderer calling the program's counted `operator new` (Windows and
  Linux counted 0.1 to 0.5). No Mac figure was taken before; the gate runs it on Windows and Linux.
- **The second board under the self-test (2026-12-24)**: with it in every start that plays, the gate's Windows PC (16
  logical cores, some eighty groups side by side) ran some sixty more boards, each a thread of its own; `replay-seek-blk`
  (machines alone, no start) then found a seek of 0.906 s of its thread's CPU against its cap of 0.9 s, its frames
  after the seek 14.7 ms each against 7 on average: a core shared with another thread makes each thread's CPU dearer.
  Under the self-test the second board now runs only in the starts that test it (`App::shadow_in_test_`): the
  clip-button groups, `gadgets` (pace-by-clock beside it) and `light-frame` (its cost to the loop). A player's program
  always runs it.
- **The note in a replay**: the replay's plate holds the top, so the three-line quit note had no room above the
  gadgets and stood over the bombs gadget; where neither place fits, it now stands lower, 16 pixels (at 1080p) from
  the screen's foot and half the gap above the gadgets, when that clears them.
- **The board moved elsewhere (review, 2026-12-24)**: a practice start (Practice from here, a stage or boss) and Start
  again put the board on another timeline, and a jump on the replay's bar (or a replay begun at a mark) moves it
  within the same replay; none restarted the board in the background. Practice kept the replay's (or the first try's)
  states and handed them to a clip of the new try, with the new try's inputs: a video of play that never happened.
  After a jump the background board, handed a frame out of order, stopped for the rest of the replay, and a clip then
  caught up from an old state or from power-on (minutes, far into a long replay). Now each starts it again from the
  board as it is (`App::clip_states_from_board`): a practice start from its own start state (copied, some 40 MB, a few
  ms), a jump from a state taken on the loop just after it (50 to 90 ms, beside the jump's own load and replay of
  frames); a jump keeps the replay's marks. `clip-button-replay` now jumps back before its clip and holds the
  background board to keep step after it; `clip-button-practice` takes Ibara's replay over and starts again, and no
  state from before the start is handed out. On the gate's busy Windows PC the jump first never came: the test
  fast-forwards eight frames a loop, faster than the replay's seek there, so the place asked for was not reached yet,
  the replay played on to its end, and the start stood still on the end page for 240 s. The test now holds the board
  until the seek has passed the place before it asks, and a stage waiting for a frame of a replay that ended goes on
  (its steps then say so) rather than standing still.
- **Merged with ghost-screen (2026-12-24)**: the Game page gained Ghost after Run-ahead, so Clip length is its fifth
  row; `clip-button-settings` picked it by its place (the fourth) and pressed Left on Ghost. It now picks the fifth.
- **`input-delay-learnt` on the gate after delay-kept (2026-12-24)**: one Windows run of the whole self-test failed
  its slow-presents row: the refresh learnt at loop 141 (30 wanted), p95 46.3 ms against 45.9, "read" 11.0 ms. The
  same tree's `input-delay` alone on the Mac passed every row (slow presents: learnt by loop 2, p95 35.1). Nothing of
  the clip button is on those rows' path: the board in the background runs only in the starts that test it
  (`shadow_in_test_`), `clip_inputs` and `collect_clips` return at once with no clip asked for. GUESS: other groups'
  load beside it; the clip-button groups' encoders take every core, so they now also wait for `input-delay`
  (`app/selftest-groups.txt`), which on the gate ends before `gadgets` anyway. NOT VERIFIED on Windows from here.

## The launcher's page (the `launcher-page` task, 2026-12-24)

`recomplauncher.json` now has `config`, `settings` and `dumps` on each ROM set's input (`app/src/launcher_page.h`). What
the page offers, its words, groups and order are the program's own Settings: Display (orientation, scaling, smoothing,
filter, filter strength, brightness, side panels, display mode, vertical sync, enemy bullets), Sound (master volume, and
each game's volume), Controls (free play), Game (CPU timing and CPU engine, both advanced; run-ahead; the ghost, off or
the best run), Gadgets (layout). Not offered: the screen and the gadgets' screen (found by name and place), bindings and
the screenshot key (pressed), the ghost file (picked), each gadget's place, latency, menu sounds, clips, language.

- **The pinned schema against the task's text.** RecompLauncher's schema at the commit `packaging/schema.pin` names
  (39e0b4fd6829) takes `config[].file` as a list of places, `[{"path": "{data}/settings.toml"}]`, not a string; the
  manifest follows the schema, which `manifest-valid` checks. A value in `set`, `defaults` and `when` is a string written
  as given, so a TOML string keeps its quotes (`"\"borderless\""`) and a number or a switch is `"60"`, `"true"`.
- **A slider's `format` is how the value is written**, not only shown (the schema's words): every slider is `"%d"`, as
  the program reads whole numbers; `"%d%%"` would write `60%`. The program reads a number with a fraction (`100.0`) to
  the nearest whole one as well.
- **`when` takes one value a key**, so the program's greying of filter strength while the filter is off ("any but off")
  cannot be said: no row has a `when`.
- **`dumps`' name.** The task's guide shows it as "Matches the verified NAME"; the pinned schema's description says
  "Matches the verified <name> disc". The names, "MAME 0.289 Ibara set", "... Ibara Kuro Black Label set", "... Pink
  Sweets set", read well in the first. NOT VERIFIED which the launcher shows now. The sizes and CRC-32s are of the whole
  zips (TorrentZips of the sets as MAME 0.289 names their files); on the Mac the self-test's three sets are such
  TorrentZips (their comment's CRC-32 of the central directory checked) and match all three.
- **Each game's volume** is in `[game.<id>]` (`volume`), so its key is `game.ibara/volume`. GUESS: the launcher takes
  what is before the last `/` as the table's name and writes `[game.ibara]` when the file lacks it; NOT VERIFIED with the
  launcher. The program reads the table's name in quotes too (`["game.ibara"]`), and a key with its table outside any
  table (`game.ibara.volume = 120`).
- **What the program copes with** (`settings_from_text`): CRLF, a UTF-8 byte order mark, quoted table names and keys,
  literal strings, a key the file lacks (its default: a file the launcher made alone leaves the first-start guide to
  come), a number out of range (to the nearest end or step, as before), a word it does not know (its default, as
  before). The program writes the whole file again whenever a setting changes in its menus: what the launcher wrote is
  kept as values, but a comment or an unknown key the launcher (or a person) added is not. The launcher edits the file
  while the program is not running; an edit while it runs is overwritten by the program's next save.
- **One source for the numbers**: the choices' words (`kWindowValues`...) and the sliders' limits
  (`kBrightnessRange`...) are in `settings.h`, used by the file's reading and writing and by the Settings page; the
  self-test finds the program's whole-number choices (orientation, run-ahead) by writing every number from -1000 to 1000
  into a file and reading back what the program keeps, and the defaults from the file the program writes for
  `Settings{}`. The help lines are one sentence each, as the guide asks: where the program's note has two, joined.
- **The steps** (group `launcher-settings`): `launcher-settings-manifest`, `-own-file`, `-empty-file`, `-start`,
  `launcher-dumps`; `manifest-valid` checks the page as well. With the manifest broken on purpose (brightness up to 160,
  a choice's word changed, a choice left out) the first three failed, naming each; put back, they pass. Tried on the
  Mac (Apple Clang) only; Windows and Linux are the gate's.
- **The gate's Windows run (2026-12-24)** failed the group's four manifest steps: `recomplauncher.json` was not in
  `build/release/package/` there, as only the Mac and Linux build rules copied it there (the Windows rule packs it into
  the zip alone). `app/CMakeLists.txt` now copies it there on every system at configure time (`configure_file`, so a
  changed manifest runs CMake again), and the step says so plainly when the file is missing. NOT VERIFIED on Windows
  from here (the Mac had the copy all along).
## The delay it first won (the `delay-sure` task, 2026-12-24)

`input-delay-learnt` (delay-kept, above) failed another task's gate on a full Windows PC. Its row "slow presents" gave
29.2 ms mean and p95 46.3 (limit 45.9), and no refresh was learnt until loop 141 (30 wanted); a present's usual time
there was 7.2 ms. A full-screen game was running on that PC, and presents with vertical sync waited for the graphics
card with the thread on the processor (7.2 ms of thread time, which the made-up clock counts). This work was done on
**the owner's Mac (Apple Silicon, macOS, Apple Clang)**. That PC cannot be reached from here, so every number below is
the Mac's: NOT VERIFIED on Windows or Linux.

**1. Where the picture is taken to be shown (`presented_`) is decided by the time off the processor again.** It is
after the return of a present that waited (off the processor, `Pacer::waited`), else after the hand-over, however slow
the present was by its own work. Light-frame's rule (any present slower than its median by 0.5 ms, by its whole time)
was put back by delay-kept's last session. It took every slow present for a picture shown a refresh late, so the next
loop aimed a refresh further on, with two frames. In the slow row that was a quarter to a third of the loops (45 to 58
of about 185), with a p95 of up to 43.3 here.

*The harm in it for a player, and its bound.* A driver that spins in its wait keeps the thread on the processor until
the refresh, so it shows no time asleep. Once one picture is late (the graphics card late with it once), the next is
handed over while that one still waits. It waits behind it, but is taken as shown at the refresh it was planned for, so
the one after it waits too: every picture a refresh late for good, each present spinning. The made-up clock now has
such a swap chain (`SimClock`'s `spin`, with one picture held a refresh late by `hold`). Without a bound, its row gave
40.5 ms mean, 239 of 239 pictures late. The bound is in `Pacer::done`. A present that did not sleep, but was handed
over before the refresh its loop planned for and returned after it, may have waited for it on the processor: if it
returned at that refresh (its own work done before the wait) or its usual time after it (the work after, as on the
made-up clock), within 1 ms either way. **Two such in a row** are taken as waits. The next picture then aims past the
one still waiting, and the chain breaks. A present that does not wait is done by its refresh, because the lead counts
its usual time; it runs a little past the refresh only when its work runs long. Its "usual time" comes from the
presents that were done by their refresh (in a chain every present spins, so their median holds the spin). With none
yet (a chain from the very start), any return after the refresh counts. One such present alone is not enough to go by.
The pacer hands a picture over about its margin (1 ms) before the refresh, so a present slow by 1 to 3 ms of its own
work often returns just after it. Taken alone (in the first form of the bound, below), in one run, it gave the slow row
17 loops of two frames and p95 36.2, against 2 and 21.7 with no bound. GUESS: a real driver that spins returns within
1 ms of the refresh, its own work aside; no such driver here.

*After review: presents that take long.* The first form of the bound counted a present that returned within 1 ms after
any refresh it spanned. On a computer whose presents take 7 ms (the full PC's), a spinning present returns 7 ms after
the refresh, so that form took none and the spinning row stayed late. In a scratch build that gave every present of
every row 7 ms more work in every loop, `input-delay-spin` failed with 14 pictures late. The window could not simply be
widened to the usual time: a 7 ms present at 144 Hz spans a refresh every time, and 230 presents of that row were taken
for waits. Hence the form above, against the loop's own target. With it, the same scratch build passed
`input-delay-spin` in three runs of three, with 2 to 10 presents taken for waits there, 4 to 5 pictures late, 19.1 to
21.8 ms mean. The rows with no spinning waits had 0 to 9 presents taken for waits there and their limits held,
except the run-ahead row in one run of three (a board frame 3.6 ms that run: 12 ms of work and a 7 ms present
overrun a refresh, 34 pictures late, 3 presents taken). The tree before failed the same way under the same 7 ms
presents in one run of three. That build of the tree before also reproduced the full PC's failure: the slow row
learnt its refresh at loop 132, 29.0 ms mean, p95 44.5 (on the PC 141, 29.2 and 46.3).

With normal presents, eight runs of the final form (three in turns with the tree before, five with every core kept
busy) all passed every step. Outside the spinning row the bound took no present in seven of them and 2 in the
eighth (busy). The spinning row had 1 to 2 presents taken for waits, 4 to 8 pictures late, 14.4 to 16.7 ms mean,
p95 at most 31.9. The slow row had 13.6 to 16.2 ms mean, p95 21.7 to 23.8, 2 to 6 loops of two frames, and learnt
its refresh by loop 2. In the three turns, against the tree before's: 60 Hz 15.81 / 15.09, 144 Hz 16.85 / 16.25,
learnt 16.42 / 17.40, no vsync 13.36 / 13.17, run-ahead 18.85 / 21.16, slow 13.84 / 18.18. The rows the pacer does not
touch moved by as much in the same runs ("before", 60 Hz 40.16 / 39.50), and neither rule decided any present of the
other rows differently, so these are noise. Light-frame's rule put back still fails (51 loops of two frames in 188),
and so does the bound taken out (239 of 239 late).

**2. Why no refresh was learnt for 141 loops.** Until a refresh is learnt, the loop runs on the board's clock (60.024
frames a second), and its presents fall at the same place in the made-up display's refresh, moving 7 us a loop. The
made-up swap chain is one picture deep, so a present waits (and a refresh is learnt from it) only when two fall within
one refresh. That happened only at a row's start. The loop that makes the made-up clock presents on it; if the first
loop's present comes before the first refresh (16.7 ms), it waits, the next waits behind it, and the two agree (in
dumps of every loop here, the first loop handed over at 7.9 ms and waited to 16.67). With 7 ms more in every present,
the made-up clock also counts the 7 ms spent in the present of the loop that made the clock, so the first loop presents
after the first refresh. Then nothing waits until the place drifts or a stall moves it. A scratch build gave the slow
row's presents 7 ms more in every loop, that loop's included: it learnt **no refresh in all 240 loops**, in both of two
runs (28 ms mean). The same build with the start below learnt its refresh by loop 2 and passed.

This is the made-up clock's start, not a player's: a player's refreshes are learnt from their own swap chain, which
the made-up one does not model either way. So the step now measures in a way a crowded PC cannot fail. In the rows
with the refreshes learnt, the made-up swap chain **starts full** (`SimClock`'s `full`: the first present waits for the
refresh after it), so the first waits come from the start whatever the loops around it took. The pictures then drain
a refresh behind for the first loops (one loop of two frames catches up), so those rows' presses begin at 100 ms
rather than 50. Left at 50, the first press fell on that loop: 33.3 ms for that press, 0.4 ms on the row's mean.

**3. The step.** `input-delay-learnt` also allows the slow row at most one loop in ten of two frames (a slow present
taken for a late picture puts the next loop a refresh further on). A new step, `input-delay-spin` (same group), holds
the spinning row to the 60 Hz row's limits and to one late picture in twenty. With every core of the Mac kept busy (10
spinning processes beside the group), **ten runs of ten passed**: the slow row 14.5 to 15.5 ms mean, p95 21.8 to 25.0,
2 loops of two frames and the refresh learnt by loop 2 in every run; the spinning row 14.3 to 15.5, p95 at most 31.3.
With light-frame's rule put back (a scratch build) the step fails: 54 loops of two frames in 186, 19.8 ms mean, p95
38.9. With the bound taken out, `input-delay-spin` fails as above. (These ten runs and the table below were made with
the first form of the bound; the final form's runs are in "After review", above.)

**Measured: the tree before (167e335) and this change, in turns** (the first form of the bound), five runs each, the
groups `base` and `input-delay` alone, on the Mac in use (a board frame 2.1 to 4.6 ms from run to run). Each cell is the mean from a press to the
picture in ms, each run in turn order, then the p95 range. Every run of both kept every step within its limits (each
tree's own steps).

| row | 167e335 | this |
| --- | --- | --- |
| 60 Hz, vsync | 15.1 15.4 16.3 17.4 15.7 (p95 22.6–31.8) | 15.5 14.9 15.7 14.8 16.6 (22.4–24.3) |
| 144 Hz, vsync | 18.0 17.2 18.1 14.9 14.6 (19.4–28.1) | 16.1 15.2 18.6 15.4 17.4 (25.6–28.1) |
| 60 Hz, vsync, refreshes learnt | 18.3 16.5 17.1 16.7 16.7 (24.3–27.3) | 15.9 16.1 17.6 17.4 19.7 (23.6–27.7) |
| 60 Hz, no vsync | 13.5 13.6 13.1 13.2 13.4 (20.5–21.4) | 13.4 13.0 13.2 13.1 14.1 (20.6–22.4) |
| 60 Hz, vsync, run-ahead | 18.6 19.5 18.0 24.4 22.1 (32.1–43.7) | 17.3 23.1 17.9 24.2 26.4 (33.3–43.6) |
| slow presents | 18.2 19.5 17.9 21.4 18.2 (31.6–43.3), 48–57 loops of two | 14.0 14.2 14.7 15.0 15.3 (21.4–26.4), 2–6 |

Averages over all three rounds run, the tree before / this (fifteen runs each; the first two rounds used earlier forms
of the step, which measured the first five rows the same way): 15.53 / 15.31 (60 Hz), 16.13 / 16.43 (144 Hz),
17.05 / 17.18 (learnt; in the first round its presses began at 50 ms, above, and without that round it is
17.02 / 16.98), 13.30 / 13.26 (no vsync), 22.40 / 21.76 (run-ahead), 19.26 / 14.59 (slow presents). The rows vary more
from run to run than the trees differ. One run of this change at 144 Hz gave 20.9; its other fourteen gave 14.7 to 18.6,
and the tree before's gave 14.6 to 18.3. The run-ahead row spans 16.9 to 28.1 over both trees. Neither rule acts in those
rows (above), so I read their differences as noise.

Cost: a few comparisons, one refresh worked out and one more ring of 120 numbers (its median taken once) per paced
loop; nothing spins, nothing new in the menus.
## Shared runs on the screen (the `board-screen` task, 2026-12-24)

- **What is where.** `board.*` is as the `board-client` task left it. The program has one `Board`, made the first
  time a board page asks something (`App::board`, `app_board.cpp`); until then nothing is made and nothing is asked,
  and the `board-screen-closed` step counts that: no `Board` and no request with the title menu and the replays page
  shown. Its five jobs (list, more, run, share, remove) are kept by `App` and taken in the loop (`board_tick`).
  Leaving a page drops them: `BoardJob` cancels its request when dropped and does not wait, so leaving takes one frame
  (15 to 16 ms in the step against a board that never answers). The pages draw only what `UiState::board`
  (`board_view.h`) says. `ui_board.cpp` asks nothing itself.
- **The files.** An opened run's replay is written to `<data>/board/<game>/open/open.toml`, the same file each time.
  Watch and practice use it as they use a replay of one's own, and Race makes its track beside it with a `GhostJob`.
  The track is then saved as the game's ghost file and chosen (name "<name>'s run"). Save to my replays copies the run
  into the board's own folder (`keep_fetched_run`), not into the player's replays folder. The replays page lists that
  folder too: those runs show the name with a gold square, never "Casual", and the folder of one's own runs is left as
  it was. A run of one's own that was shared keeps its code in `shared.json` (`remember_shared_run`), and the replays
  page shows that code in gold. Remove asks the board and then forgets it. A run of another game opened by its code
  is refused with a line naming that game.
- **Not ranked.** A replay is said to be not ranked before it is sent when it is Casual, a practice start, or its
  settings are not the factory ones (`factory_settings` of `replay_check.h`). The line only warns in advance: the
  board's own check decides whether a run is ranked.
- **Settings.** `[general]` gains `share_told` (the page saying what is sent has been answered Yes once) and
  `share_name` (the last name sent). A No on that page leaves both as they were.
- **Under the self-test** the board's transport is `SelftestState::board_transport` (a stand-in board in
  `board_screen_selftest.cpp`: config, share, open, remove, the two lists; switched to offline, empty, switched off,
  slow or never answering), and the clipboard is `SelftestState::clipboard`. The network and the system's clipboard
  are never touched. Outside the self-test the clipboard is SDL's (`SDL_SetClipboardText`, `SDL_GetClipboardText`,
  a paste cut at 256 bytes).
- **The self-test's mouse.** A click pushed as an SDL event lands in render-output coordinates. Under the hidden
  window those differ from the canvas, so the first run's clicks missed everything. The group calls `Ui::mouse_move`,
  `mouse_down` and `wheel` with canvas coordinates, as the other screen groups do.
- **The group (`board-screen`, phase 108).** It covers:
  - a casual and a plain replay shared by keys, pad and mouse;
  - the code drawn and copied;
  - the shared run found among Top scores and Newest;
  - a code typed by the pad's letter wheel, a bad paste refused, and a pasted code opened;
  - the three check states;
  - the run watched to its end with the bar used, practice taken over from it, its ghost made and raced, and the run
    saved;
  - the quiet lines (loading, offline, empty, switched off with the board's message);
  - leaving while the board hangs;
  - 24 pictures of the title menu and the pages, wide and upright, English and Japanese, with no ink problem.

  The widest name (twelve W) fits its column. In the narrow upright list a day that does not fit is shown without
  its year (`shared_day_short`); the run's panel shows it whole. The group took 39 to 41 s on the Mac.
- **The title menu has ten entries.** Shared runs sits after Museum, so Games and Quit moved to 8 and 9. The
  self-tests that choose those entries by their place were changed to match (`selftest_select.cpp`,
  `selftest_first_starts.cpp`), and `type-title-menu` counts the new entry (`selftest_pictures.cpp`). Phase 1 had
  stood still at its last stage when it chose entry 8 to quit and opened Games instead.
- **Share on the replays page.** Q / LB (and PageUp, the same key there) is now Share. It used to jump six rows up,
  with no jump down to match (E / RB is Save as a ghost). The list still moves by up and down, the wheel and the
  mouse. In the wide layout Share is drawn over the list, at the right of the count, not on the key line. With it on
  the key line, the lane left at the line's right for the page's notes fell from about 366 px to 221 at 1920 wide.
  That is under the 300 that `draw_keys` wants, so "Can't save the ghost: …" went up over the panel's note, and
  `ghost-screen-kept` failed. Upright, the keys wrap and Share is among them.
- **After review.**
  - Opening a run now deletes everything the run before left beside `open.toml` (`delete_replay`: rank story,
    marks, places, ghost). It also closes the bar's places kept in memory under that name, so another run's rank story
    or places can't come back.
  - Leaving a run's panel or the page stops a ghost still being made.
  - While a code or a name is typed, Q and E are letters, so the tab keys shown on the keyboard are PgUp and PgDn
    (`Ui::cap`). The tabs move right only when that wider name would not fit the margin.
  - The day column is whole or year-less for the whole list.
  - Newest shows no place.
- **Tried only on the Mac** (Apple Clang): the build, and these groups passing alone on the final tree:
  `board-screen`, `select` (with `first-starts`, `blk`, `pink`) and `ghost-screen`. `replay-screen`,
  `practice-screen` and `challenges` passed before Share moved over the list. Windows (MSVC) and Linux (GCC) are
  untried.
- **Merged with clip-button (2026-12-24).** The clip work put "Screenshots and clips" in the pause menus, so Quit to
  menu went down one row. `board-screen` chose it by its place and missed it, so the steps after it (race, quiet,
  leave) failed. It now goes to the last entry. On the gate's Windows PC `board-screen-watch` then got no jump. Its
  Right came 30 loops into the shared run, and the replay's seek, slower there than the replay itself, had not
  reached the place asked for. The replay played on to its end and the jump never came, as clip-button had found.
  The step now holds the board until the seek has passed that place plus 120 frames (two minutes at most), then lets
  it go and presses Right.
- **`gadget-screen`'s menu picture on the busy Mac gate (2026-12-24).** One run of the whole self-test on the Mac
  failed "ibara menu picture: drawn 2 more times in 40 loops with nothing changing", after 2 in the 40 loops before,
  "nothing it shows changed". Alone it passed on the same tree (0 and 0). This group puts the dashboard on made-up
  screens (`opt_.screens`), and the event filter then lets the computer's own display events through. Each of them
  runs `screens_changed()`, which marks the gadgets' screen to be drawn again even when the made-up list stays the
  same. Its own window's events mark it too. GUESS: the gate's load (some eighty programs, each with its windows)
  made the window server send such events then. Nothing of `board-screen` is on that path. Under the self-test the
  program now counts those events from the system (`SelfTest::gadget_outside`). The step allows a redraw only where
  one came in the same stretch, at most one redraw an event, and says how many came. A redraw that no event explains
  still fails it. Not confirmed on the gate yet.
## At home on a handheld (the `handheld` task, 2026-12-25)

Worked on the owner's Mac (Apple Silicon, Apple Clang); Windows and Linux are left to the gates.

- **A suspend is seen by two clocks** (`app_resume.cpp`). On Windows the loop's clock (`SDL_GetTicksNS`) counts on
  through a sleep. On Linux and macOS it stands still and only the wall's clock moves. So a loop in play whose clock
  stood more than 10 s, or a loop in which the wall's clock moved more than 5 s further than the loop's, pauses play
  (first 60 s; a review found a handheld asleep under a minute woke unpaused on Linux and macOS, where the wall's clock
  is the only sign).
  It also drops the pacer's debt and empties the sound queue. The self-test makes both up (`SelfTest::mono_skew_ns`,
  `wall_skew_ns`); no real sleep was tried.
- **A sound device going and coming** (SDL3's `SDL_EVENT_AUDIO_DEVICE_REMOVED` / `ADDED`): the sound is closed when
  its device goes and opened again on the default when a playback device comes. The gains are kept in `Audio`.
  Another device going (a screen's HDMI sound) does nothing. This was tried only with pushed events.
- **Keys typed into a field** (a board code, a challenge's name) go past `Ui::nav`. Before this task they left the
  hints as the pad's if the pad was used last. `Ui::key_typed` now makes them the keyboard's. `board-screen-code`
  caught it: "the tabs' keys shown are NOT PgUp and PgDn".
- **`gadget-screen`'s paused count on the gate again** (2026-12-25). One run of the whole self-test on the busy Mac
  failed "ibara paused: drawn 1 times in 30 loops paused". The same tree passed alone here twice. While paused, the
  board's frame stands, so only `gadget_dirty_` can draw it again: a screen's change or the gadgets' window's own
  events (the menu's count already allows for those, `SelfTest::gadget_outside`). A setting does it too, but none is
  changed there. GUESS: the window server's events under the gate's load, as in the `board-screen` note above. The
  paused count now allows for those events as the menu's does, and says how many came. A redraw they do not explain
  still fails it, and the note then says whether what the gadgets show changed. Not confirmed on the gate yet.
- **The review's other findings.** The replay bar's help line named PgUp PgDn after a pad's A. Its hints now follow
  the last of the pad and the keyboard pressed in play too (`app_events.cpp`). It is drawn outside `Ui::draw`, so it
  takes the 12 px least size itself. The replay's plate said "Hold Insert to fast-forward" with a pad in use; fast
  forward and frame advance have no pad button by default, so with a pad that hint is left out (`app_present.cpp`).
  The Museum's own header got `draw_header`'s lift. The Museum, the rank's story and the bar are now pictured at
  1280 x 800 by their own groups, since they need a catalogue, a told credit or a replay. That found the rank page's
  moments too low for their grown letters at that size: each row now grows with them (`ui_rank.cpp`).

## Version 0.5.0 (the `release-0-5-0` task, 2026-12-25)

Done on the owner's Mac (Apple Silicon, Apple Clang). `app/VERSION` is 0.5.0; everything that states the version
reads that file as before (the program's `ROSEGARDEN_VERSION`, About, the log's first line, the update check's
comparison and the User-Agent `RoseGarden/0.5.0` of the update check and the replay board, the board's `version` on
a share, Recomp Achievements' `rl_ach_set_info`, the release files' names through `make_release.cmake`,
`packaging/linux/build.py` and `packaging/macos/build.py`, the README.txt files' `@VERSION@`, Info.plist). On this
Mac `ibara smoke --only release packaging practice-screen ghost-screen board-screen replay-screen` made and checked
`RoseGarden-0.5.0-macos-arm64.zip` and `-macos-x64.zip` (`release-zip-contents`, `manifest-valid`): 49 steps passed.

**Files written by 0.2.0, read by their readers' own rules** (read in the code at d863161, the 0.2.0 task's commit, and
now; nothing here was written by a real 0.2.0 build):

- *Save states.* `app/src/states.cpp`: magic `RGSTATE`, format 1, at 0.2.0 and now; a file of another format says
  "another version" and is not loaded. Inside it the machine's state, `runner/machine_state.cpp`: magic `IBSTATE`,
  `kVersion` 2 at 0.2.0 and now, with the ROM set's program CRC after it. Since 0.2.0 every device's `save`/`load`
  writes and reads the same fields in the same order when the state is not a run-ahead quick state (`StateWriter::quick`
  false: the `if (!w.quick)` and `if (r.quick)` branches leave the full form as it was; the code model's `save`/`load`
  layout is unchanged, its new members are not saved). So a 0.2.0 state of the same ROM set loads as before, and the
  version was rightly not raised. The state's own recording is a replay's text (below).
- *Replays.* `parse_replay` (`app/src/replay.cpp`) has no format number: it reads the keys it knows and skips any
  other. Every key 0.2.0 wrote (`game`, `frames`, `clock`, `clock_day_of_week`, `casual`, `credit`, `cpu_timing`,
  `recorded`, `stage`, `score`, `end_ram_crc`, `end_picture_crc`, `eeprom`, and `[[input]]` with `frame`, `button`,
  `hold`) is read the same; the button names are unchanged. The two new keys, `practice` and `pokes`, are absent from
  a 0.2.0 replay, which so reads as a plain credit with no writes, as it was. The board is held to MAME's frames
  by the gate's reference cases as at 0.2.0, so a replay plays to the same end. What 0.5.0 keeps beside a replay
  (`.moments`, `.rank`, `.marks`, `.ghost`) is made when first asked for (the bar's moments on its first playing, the
  rank story told on a worker when its page is opened), so an old replay lacks nothing.
- *Settings.* `settings_from_text` (`app/src/settings.cpp`) reads a key it does not know quietly and a missing key as
  its default. All 42 keys 0.2.0's reader took are still taken (compared by script, `local/`), with the same words for
  each choice (`kWindowValues` ... `kCpuEngineValues` are 0.2.0's lists) and the same rounding and limits for the
  numbers (filter strength 10-100 by 10, brightness 50-150 by 5, master volume clamped to 0-100, each game's volume
  50-150 by 5, latency the nearest of 30/50/80/120). The 22 new keys take their defaults, so the new settings are off
  (enemy bullets, ghost, run-ahead) or automatic (the screen and the gadgets' screen) as for a new player. One thing
  reads the same but means another place: `menu.title_index` remembers the title menu's row by number, and the menu
  has more rows now (Museum, Shared runs), so a 0.2.0 file may open the menu on another row.
- *Saves.* The EEPROM (`{data}/<game>/saves/eeprom.nv`, 0x200 bytes as MAME's NVRAM) is read and written by the same
  code (only the rename became `replace_file`); achievement records and the score pace's best likewise
  (`ach_records.cpp` keeps its own format check, unchanged).

**Licences.** What each release links or ships, against `THIRD_PARTY.md` and `licences/`:
- All: MAME's BSD-3-Clause files, SDL 3, miniz (now also the shared replays' zlib streams), stb_truetype, the Noto
  fonts, Recomp Achievements with rcheevos and cJSON, SLJIT. Each has its text in `licences/` as before.
- Windows: the clips' Media Foundation and the board's WinHTTP requests are Windows' own (loaded or linked from the
  system); `mfuuid.lib` is the Windows SDK's static GUID library. No new file in the zip.
- Linux: libvpx 1.17.0 and libopus 1.5.2 (clips) linked statically: `licences/libvpx.txt` (LICENSE then PATENTS) and
  `licences/libopus.txt` (COPYING), as `make_release.cmake` already made them; libcurl is the system's, loaded at run
  time (the board's requests now as well as the update check's).
- macOS: the release is one universal app thinned into two zips, which does not link libvpx or libopus (CMake builds
  the free encoder only for one processor), so the Mac zips carry no such text; checked: `release-zip-contents` on
  this Mac found 11 texts in each zip. The earlier "Licence texts in the releases" paragraph of THIRD_PARTY.md read as
  if the Mac zips carried libvpx's, libopus's and the AppImage runtime's: rewritten system by system.
- The self-test's package step (`check_licences`, `selftest_release.cpp`) now holds every text it requires to words
  of that licence (`licence_texts`: its project's name or copyright holders and a clause; libvpx's must hold Google's
  "Additional IP Rights Grant (Patents)", libopus's the royalty-free patent licences), refuses a text in `licences/`
  it does not know, and checks that the release's THIRD_PARTY.md names every library linked or shipped on that system
  (libvpx and libopus where `clip::free_encoder_built()`). The words were read from the fetched sources in this
  build (`_deps/opus-src/COPYING`, `libvpx/src/rg-libvpx-build/LICENSE` and `PATENTS`, SDL's `LICENSE.txt`, Recomp
  Achievements' three) and from an earlier stage of a one-processor build, which held `libvpx.txt` and `libopus.txt`.
  NOT VERIFIED here: the Windows zip and the Linux tarball and AppImage, which the gates check.

**"Nothing is ever sent anywhere"** stood in README.md, the Windows and Mac README.txt and `run_log.h`. The program's
own texts never said it (Settings' update rows say they ask GitHub). Each place now says the log is never sent, and
README.md and the three README.txt say what goes over the network and when: the update check (once a start unless
off, or when asked; not under RecompLauncher, `App` starts it only when `!launcher_`) and the replay board (only once
Shared runs is opened or a run shared: `board-screen-closed` counts no `Board` and no request before), with what a
share sends taken from the Share page's own lines and `board.cpp`'s request body.

**Pictures** for README.md (`docs/images/practice.jpg`, `replay-bar.jpg`, `shared-runs.jpg`): the self-test's
`practice-screen-change-run.png`, `replay-screen-bar.png` and `board-screen-list-readme.png`, 1920 x 1080 scaled to
1280 x 720 (Lanczos) and saved as JPEG at quality 88, as the present ones are 1280 x 720 JPEGs: 110,790, 209,684 and
111,745 bytes. The ghost's pictures (`ghost-screen-beside-*`) show it too faint at that size to add anything, so none
was taken.
- The first practice picture, `practice-screen-chosen.png` ("From a stage"), showed eight of its twelve tiles empty:
  the tiles are made by the picture worker, which plays the whole game, and the self-test reaches only the first few
  stages in its time. The "From your run" page (a replay chosen, its preview playing) is whole, so it is the picture
  now, captioned for what it shows.
- The first Shared runs picture, `board-screen-top.png`, showed the self-test's own leftovers: the `WWWW...` row that
  tests the widest name and a toast of an earlier step. `board-screen-pictures` now also makes
  `board-screen-list-readme.png` (wide, English): the list without that row, the first row chosen, after the toast has
  gone, held to the same rule (every line inside its box) as the step's 24 others.

**Review fixes.**
- What a share sends: the replay's `clock` line is the board's clock at power-on, which is the computer's local date
  and time to the second when the game was started (`App` sets it from the local time), not a day. README.md, the three
  README.txt, the release notes and the program's own Share page (`share_tell_board`, en and ja) now say the date and
  time; the long line still fits (`board-screen-share-tell-*`, `copy-fits`).
- Removing one's own run is a third request to the board (a DELETE with the run's code and the key kept for it in the
  data folder): the network sections now say the board is reached when Shared runs is opened, a run is shared or one of
  one's own is removed.
- The Linux program links libstdc++ and libgcc statically (`-static-libstdc++ -static-libgcc`): GPL-3 with the GCC
  Runtime Library Exception 3.1, which allows that in a program under any licence. THIRD_PARTY.md now names them,
  `make_release.cmake` writes `licences/GCC-runtime.txt` into the Linux tarball and AppImage (a header naming the two
  libraries and the exception's address, then the build system's GCC copyright file that holds the exception's text,
  with a warning if none is found), and `check_licences` requires that text and the names on Linux. NOT VERIFIED here
  (no Linux build on the Mac): the gate's Linux package step checks it.
