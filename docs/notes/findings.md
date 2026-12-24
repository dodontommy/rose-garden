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
