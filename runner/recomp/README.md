# The recompiler (`runner/recomp/`)

SH-3 code made into x86-64 or arm64 machine code in memory, on the player's PC, from the player's own ROM set, and
proven against the interpreter block by block. Nothing of a ROM is stored or shipped: blocks are translated while
the game runs and forgotten when it stops. The interpreter (`runner/sh3.cpp`) stays the reference and runs whatever is
not translated.

**Status: built and proven alone.** The machine (`ibara::Machine`, and so RoseGarden.exe and ibara-headless) does not
use it yet; only `ibara-recomp-check` does.

| File | What it is |
| --- | --- |
| `CMakeLists.txt` | SLJIT, fetched at a pinned commit (SHA-256 checked) and built from source; the `ibara-recomp` library; the check |
| `sljit_config/` | SLJIT's configuration: no allocator of its own (ours, below), no verbose or debug output |
| `exec_memory.*` | The memory machine code lives in, never writable and executable at once |
| `translator.*` | One block: SH-3 instructions to SLJIT, one function per block |
| `engine.*` | `Sh3::run_until` with blocks where they can run and the interpreter for the rest; the table of blocks |
| `stepper.*` | The interpreter's two loops (both timings), one instruction at a time |
| `drc_ops.*` | The cache timing's per-opcode table (cycles, kind), repeated from `sh3.cpp` |
| `sh3_access.h` | How the recompiler reaches the CPU's private state (`sh3.h` names it a friend; nothing else changes there) |
| `probe_bus.*`, `block_check.*`, `play_machine.*`, `check_main.cpp` | `ibara-recomp-check`, the proof |
| `check_blocks.py` | Plays every scenario of the three games, both timings, through the proof |

## What a block promises

A block starts at any address outside a delay slot and runs to a branch and its delay slot (BRA, BSR, BRAF, BSRF,
JMP, JSR, RTS, BT/S and BF/S; BT and BF end it without one), or to 64 instructions, or to the end of plain memory
(ROM, work RAM; not the 8 bytes of RAM whose read the idle-loop speedup watches). RTE, TRAPA, SLEEP, LDC Rm,SR,
LDC.L @Rm+,SR and the opcodes MAME's recompiler calls illegal never enter a block: the interpreter's loop runs them,
as it does a branch whose slot is one of those.

Inside a block every integer instruction `sh3.cpp` executes is either translated or **handed to the interpreter**:
the block calls `Sh3::execute_one` for that one instruction and carries on. Each block keeps one flag per
instruction, so the engine counts both, translated and handed, as blocks are made and as they run, and
`ibara-recomp-check` names the handed ones it met. Handed today: MAC.L, MAC.W, the banked-register forms of LDC/STC,
SGR/SSR/SPC/DBR to and from memory, LDC Rm,DBR, PREF, MOVCA.L, LDTLB, CLRS, SETS, the FPU's few SH-3 encodings; and in
the cache timing every other instruction MAME's recompiler runs as a C function (`cfunc` in `drc_ops.cpp`), whose
cycle and penalty rules there are the interpreter body's own. DIV1, ADDV, SUBV, SHAD and SHLD, C functions too, touch
only registers and charge nothing extra, so they are translated in both timings (in the cache timing with the opcode
left in `arg0_`, as the loop leaves it).

**Registers live in the CPU's state.** Every SH-3 register is read from and written to `Sh3`'s own fields as each
instruction runs. Only the cycle count (`icount`), and in the cache timing the recompiler model's gathered cycles and
code position, are held in host registers, and they are stored before every call out of the block (every bus access,
every handed instruction) and at every exit. A device that looks at the CPU during an access, an interrupt taken at
the block's end, and a slice that ends there all see the state the interpreter would have.

**Cycles are the interpreter's, in both timings.**

- *Interpreter timing* (the machine's default). Each instruction takes 1 + its extra cycles off `icount` exactly
  where the interpreter does, and the accessors themselves (`read_byte` ... `write_long`, called from the block) add
  what they add. After each instruction outside a delay slot the block looks at `test_irq_` (only when a call could
  have set it) and at `icount`: a pending interrupt, or the end of the slice, makes it leave at that instruction's end,
  and the engine does what the interpreter's loop does there (`check_pending_irq`, or return). A branch's delay slot
  can be cut from its branch by the slice's end, as in the interpreter: the block leaves with `s_.pc` at the slot and
  `s_.delay` holding the target.
- *Cache timing* (`--cpu-timing cache`, which players use). The block runs MAME's recompiler model as `sh3.cpp`'s
  `run_until_cache` does: the per-instruction cycles gather in `pending_` and are taken off at accesses, branches and
  sequence ends; the icache penalty before groups 0, 4 and 15; the access penalty inside each access; the walk over the
  code model's descriptors (`ShDrcCode`), leaving where the model would jump through its hash table or check a
  sequence head (the engine finishes that step with the stepper). The slice ends where the model's cycle check goes
  below zero, and the block leaves there.

So at every bus access and at every block end the cycle count equals the interpreter's, the slice stops at the same
instruction, and an interrupt is taken at the same instruction. Where the block cannot promise that, it leaves before
the point and the interpreter carries on.

## Code written over

A block translated from work RAM keeps a copy of the bytes it was made from. Two things notice a write over it:

1. **At entry**, the engine compares the block's bytes in RAM with its copy (`memcmp` of 2 bytes an instruction,
   11.5 to 14.7 bytes on average over the scenarios). Different bytes: the block is dropped and translated again from what RAM holds now.
2. **While it runs**, every write the block makes goes through a helper that, after the bus has done the write,
   checks whether the address falls inside the block's own bytes (one subtraction and compare); a write that reached
   a device (which may have started a DMA into RAM) compares the bytes again; a handed instruction that may write
   does the same. Then the block leaves before its next instruction, and the interpreter fetches what is there.

Blocks from ROM are never checked. The games copy most of their code into work RAM and run it there, so the check is
paid on nearly every block run: one `memcmp` of about 14 bytes before the run (a run is 6.5 instructions on average,
about 60 ns of machine code in the interpreter timing and 95 in the cache timing; the compare was not timed apart), and a subtraction and compare per write.
`docs/notes/findings.md` has the counts.

## Memory: never writable and executable at once

`exec_memory.h` maps its own chunks of 8 MB (64 MB at most; full, every block is forgotten and the memory starts
again). The pages that hold code are read-only and executable, the rest read-write. To add a block, the page where
the last block ended is made writable, SLJIT writes the block, and the pages it touched are made executable again: two
protection changes per block translated, none while code runs. One thread does both.

- Windows: `VirtualAlloc` read-write, `VirtualProtect` between `PAGE_READWRITE` and `PAGE_EXECUTE_READ`,
  `FlushInstructionCache` after each block.
- Linux: `mmap` read-write anonymous, `mprotect` between `PROT_READ|PROT_WRITE` and `PROT_READ|PROT_EXEC`. A system
  that refuses executable pages (SELinux `deny_execmem`) leaves the recompiler unavailable, and the interpreter runs
  everything.
- macOS: `mmap` with `MAP_JIT` (which arm64 requires); the thread switches the mapping between writing and executing
  with `pthread_jit_write_protect_np`, then `sys_icache_invalidate`.

Without executable memory (`Engine::available()` false) nothing is translated.

## The proof

`ibara-recomp-check` plays a scenario's inputs on the interpreter (its own copy of the machine's frame loop,
`play_machine.cpp`, through the recompiler's engine). Every time the engine reaches a block:

1. The CPU's whole state is saved and the **interpreter** runs the block's instructions one at a time (the stepper)
   on the live board, while a recording bus (`probe_bus.cpp`) notes each access the program makes (size, address,
   data, the cycle count and PC at that moment) and, for an access that reaches a device, what the device did to the
   CPU (interrupt requests, an aborted slice, a spin, the exception registers; in the cache timing the cache model a
   write to its address array changes).
2. The state is put back and the **translated block** runs from it, the bus replaying the recording: each access must
   be the same, in the same order, at the same cycle and PC; reads get the recorded values and devices' effects are
   applied again, so nothing reaches the board twice. Instruction fetches and the code model's reads are not the
   program's and are served from plain memory.
3. Every register (R0-R15, the banks, SR, PR, GBR, VBR, MACH, MACL, SSR, SPC, SGR, DBR, the delay slot), the cycle
   count, the slice, the interrupt state, and in the cache timing the recompiler model's state (`pending_`, `drc_pc_`,
   the code position) and the cache model are compared, as are the number of accesses and whether the slice ended.
   A block that stopped early (an interrupt pending, a written instruction) is compared with the interpreter run
   again on the same recording for as many instructions.
4. Play goes on from the interpreter's state. A cache-timing run that compiled the code model compares both runs
   against the model as it was before.

The first difference stops the check: it names the timing, the block (address and opcodes, handed ones marked), how
far it got and what differs, then finds the first instruction that differs by translating the block cut shorter and
comparing again: the shortest cut that differs ends at it; when every shorter cut agrees, it is the block's last
instruction, or its closing branch and delay slot (named together, as no cut separates them). Beside it the headless
runner's own `Machine` plays the same inputs, and the CPU and work RAM of the two must be alike at the end of every
frame: that proves the check's copies of the machine's loops (`stepper.cpp`, `play_machine.cpp`, `drc_ops.cpp`) are
the machine's.

Run it over everything with

    uv run python runner/recomp/check_blocks.py [--only SCENARIO ...] [--timing interpreter|cache] [--frames N]

which plays each scenario of `scenarios/` in both timings, at most half the cores at once and at low priority. A
scenario is proven in pieces of 3000 frames side by side (`--check-from`): the piece from frame A plays the frames
before A on the interpreter's loops alone, still compared with the runner's `Machine` every frame, and proves every
block run from A on.

`ibara-recomp-check --speed` plays a scenario on the recompiler and on the plain interpreter and gives both speeds; one
run in 64 checked is also timed again on its recording, interpreter against machine code (the block-only measure).
Results are in `docs/notes/findings.md`, "The recompiler's blocks".
