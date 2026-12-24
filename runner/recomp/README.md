# The recompiler (`runner/recomp/`)

SH-3 code made into x86-64 or arm64 machine code in memory, on the player's PC, from the player's own ROM set, and
proven against the interpreter block by block. Nothing of a ROM is stored or shipped: blocks are translated while
the game runs and forgotten when it stops. The interpreter (`runner/sh3.cpp`) stays the reference and runs whatever is
not translated.

**Status: in the machine.** `ibara::Machine` runs its CPU on it when asked (`machine_engine.h`):
`ibara-headless --engine recomp`, and RoseGarden.exe wherever the system gives it executable memory (below, "In the
machine"). The interpreter stays the default of `ibara-headless` and the reference of every check.

| File | What it is |
| --- | --- |
| `CMakeLists.txt` | SLJIT, fetched at a pinned commit (SHA-256 checked) and built from source; the `ibara-recomp` library; the check |
| `sljit_config/` | SLJIT's configuration: no allocator of its own (ours, below), no verbose or debug output |
| `exec_memory.*` | The memory machine code lives in, never writable and executable at once |
| `translator.*` | One block: SH-3 instructions to SLJIT, one function per block |
| `engine.*` | `Sh3::run_until` with blocks where they can run and the interpreter for the rest; the table of blocks; links |
| `stepper.*` | The interpreter's two loops (both timings), one instruction at a time |
| `drc_ops.*` | The cache timing's per-opcode table (cycles, kind), repeated from `sh3.cpp` |
| `cache_layout.*` | Where the cache model keeps what the machine code reads inline, checked against the model at start |
| `sh3_access.h` | How the recompiler reaches the CPU's private state (`sh3.h` names it a friend; nothing else changes there) |
| `probe_bus.*`, `block_check.*`, `play_machine.*`, `check_main.cpp` | `ibara-recomp-check`, the proof |
| `written_over.*` | The proof's own small programs that write over translated code (no ROM bytes) |
| `every_form.*` | The proof's own program that runs every instruction form, with varied operands (no ROM bytes) |
| `sh3_asm.h` | The few lines of SH-3 assembly those two programs are written in |
| `profiler.*` | `ibara-recomp-check --profile`: where a play's time goes (Windows only) |
| `check_blocks.py` | Plays every scenario of the three games, both timings, through the proof |
| `machine_engine.*` | The recompiler as the machine's CPU engine (`ibara::CpuEngine`, `runner/machine.h`) |
| `prove.py` | Plays every scenario on the machine with each engine, side by side, and compares their traces |

## In the machine

`ibara::Machine` (`runner/machine.h`) runs its CPU through a `CpuEngine` when it has one, else through
`Sh3::run_until`, the interpreter. `use_recompiler(machine)` (`machine_engine.h`) gives it the recompiler: an `Engine`
on the machine's own CPU, bus, ROM and RAM. It returns false, and the machine stays on the interpreter, where the system
refuses executable memory (an SELinux `deny_execmem` policy; and RoseGarden's self-test refuses it on purpose,
`refuse_exec_memory`). The engine is not state: nothing of it is saved, and a save state or a replay made on one engine
plays on with the other. What the machine tells it:

- `begin_frame()`: each video frame. **No hitch**: the engine may spend at most 3 ms of a frame translating
  (`Engine::set_translate_budget`); once it is spent, a block not yet translated is not translated in that frame (nor
  linked to): the interpreter's loop runs its instructions, as it runs anything the engine has no block for, and the
  block is translated in a later frame. What is computed is the same either way. Without it, the first frames of a
  game, the first frames of a new stage and the frame after the code memory filled up (every block forgotten) took up
  to 54 ms (findings.md, "The games on the recompiler").
- `ram_changed()`: work RAM written from outside (`Machine::poke_work_ram`): the epoch moves on.
- `state_loaded()`: every block is forgotten (they were made for the code model and RAM before the load) and the epoch
  moves on.

The CPU timing may change between frames (`Machine::set_cpu_timing`): the engine forgets its blocks at the next run, as
before. A CPU trace (`Machine::set_cpu_trace`) runs every instruction on the interpreter's loop.

`ibara-headless --engine interpreter|recomp` (the interpreter by default, so every check stays what it was) and
`--sound-trace FILE` (each frame's samples' CRC) and `--speed-out FILE` (the machine's own time, each frame's, and the
recompiler's counts) are what `prove.py` uses:

    uv run python runner/recomp/prove.py [--only SCENARIO ...] [--timing interpreter|cache] [--frames N] [--no-states]

plays every scenario of `scenarios/` on both engines in both timings, at most 8 runs at once (each holding a slot, at
low priority), and compares every frame's work RAM CRC, picture CRC and sound CRC; it names the first frame that
differs and what differs there. Then each engine plays the second half again from the state the other saved at the
middle, which must give the first run's lines. It prints both engines' speed and longest frames.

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

**Registers in host registers.** R0-R15, SR, PR, GBR, MACH and MACL that a block uses at least twice are held in host
registers (as many as SLJIT leaves to spare on the host; the most used first), loaded when first read and written back to `Sh3`'s
fields at every exit, before every link and before every handed instruction; the others are read and written in
`Sh3`'s fields as each instruction runs. The cycle count (`icount`), and in the cache timing the recompiler model's
gathered cycles, are held too. Around a call into the bus they stay where they are, except the cycle count and the PC,
which are stored first (and the host's scratch registers, saved and loaded again around the call): a device reads
neither the general registers nor SR's T, S, Q and M (the rest of SR changes only by instructions that end a block or
are handed over, so memory holds it). The proof checks that promise on every device access (below). An interrupt taken
at a block's end and a slice that ends there see the state the interpreter would have.

**Work RAM is reached directly.** A read or write of work RAM (aligned; for a read, not the 8 bytes the idle-loop
speedup watches) is made by the machine code itself, big-endian as `Sh3Bus::Direct` makes it; every other address goes
through `Sh3::read_*`/`write_*` and the bus as before. A direct write flags its 4 KB page as the bus does
(`Sh3Bus::Direct::ram_written`), and looks up a byte per 128 bytes of RAM (the code map, one where some block's code
lies) to tell the engine when it wrote over code (below). In the cache timing the cache model's commonest cases run
inline too: the access penalty of a hit (on the line used last: nothing moves but a write's dirty bit; on another line:
its LRU bytes moved as `cache_access` moves them) and the icache's tick (the write-back or precharge in progress); a
miss, and a write-back in progress, call the model. Before an icache update the machine code skips the line lookup
when nothing since the last update in the block could have touched the model and `drc_pc_` is unchanged: the line is
then the one used last and the access is a hit that changes nothing. The inline cases read the model's bytes where
`Sh7709sCache` keeps them; `cache_layout.cpp` checks that layout against the model itself once at start (a changed
layout leaves every case to calls).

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

## Links

Where a block ends and the next could follow at once (its last instruction's successor, a branch's target, the cache
timing's next sequence or its jump through the code model's hash table), the block jumps straight into the next
block's code through a **link cell** of its own instead of returning to the engine. The cell holds the target block
and is trusted only while three things hold, tested in the machine code before the jump: the target is the same (for a
register's target: RTS, JSR @Rn, JMP), the generation is the same (the engine's table of blocks unchanged since the
cell was filled, and for a jump through the hash table the code model's size too: no code compiled into it), and the
target's RAM is as translated (its check epoch, below). Otherwise the block asks the engine (`Engine::link`), which
does what the interpreter's loop would do on its way to that block without compiling (the code model's checks), fills
the cell, or says no and the block leaves. The engine also keeps its answers for targets found by their PC alone (a
jump through the hash table; in the interpreter timing a register's target) in a table by target, the **jump cache**,
trusted on a cell's terms: a register's target changes often and a cell holds one. The machine code reads the jump
cache itself when its cell fails, and fills the cell from it, before it asks the engine. Each link does on its way
what the engine would do between the two runs (the counts, the cycles gathered).

A small block that branches back to its own start and reaches nothing outside the CPU (no access but the cache
model's, nothing handed over: a delay loop) is emitted a second time as a loop, its registers held from one pass to the
next: the link to itself is a jump back, after the engine's link checks made once on entry (nothing in such a loop can
change their answer).

## Code written over

A block translated from work RAM keeps a copy of the bytes it was made from. The engine compares the copy with RAM
before a block runs (or a link enters it) unless nothing could have changed RAM unseen since the last compare: each
block remembers the **epoch** it was last found the same in, and the epoch moves on whenever RAM may have changed
where the machine code does not look:

- a write to the DMA controller's registers (only a DMA moves RAM behind the CPU on this board, and only a write
  there starts one; the proof checks that no other device access writes RAM);
- an instruction handed over, or run by the interpreter's loop outside a block, that may write memory;
- RAM changed from outside (a state load, a poke): `Engine::ram_changed`.

A write the machine code makes itself, or makes through the bus to RAM, finds in the code map whether some block's code
lies there; the engine then marks those blocks to be compared again, and if the running block was among them, it
leaves before its next instruction and the interpreter fetches what is there. Different bytes at a compare: the block
is dropped and translated again from what RAM holds now. Blocks from ROM are never compared.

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
  with `pthread_jit_write_protect_np`, then `sys_icache_invalidate`. That switch is the **thread's**, for every
  `MAP_JIT` page, not one mapping's: when one thread runs two boards (the practice screen, a replay beside a credit),
  writable for one board's block is writable for the other's code too. So the thread is at executable whenever control
  leaves `ExecMemory`: the constructor tries writable first and executable last, `reset()` changes nothing under
  `MAP_JIT` (`generate()` makes writable what it writes), and only `generate()` switches to writable, for as long as
  it writes. Before, the constructor and `reset()` ended at writable, and the next block of another board on that
  thread raised SIGBUS (findings.md, "Two boards on one thread"; the self-test's `engine-two-boards`). Windows and
  Linux protect each mapping's own pages and are not concerned.

Without executable memory (`Engine::available()` false) nothing is translated.

## The proof

`ibara-recomp-check` plays a scenario's inputs on the interpreter (its own copy of the machine's frame loop,
`play_machine.cpp`, through the recompiler's engine). Every time the engine reaches a block:

1. The CPU's whole state is saved and the **interpreter** runs the block's instructions one at a time (the stepper)
   on the live board, and on through the blocks a link would reach after it (16 links at most; the translated run is
   held to as many), while a recording bus (`probe_bus.cpp`) notes each access that reaches a device (size, address,
   data, the cycle count and PC at that moment) and what the device did to the CPU (interrupt requests, an aborted
   slice, a spin, the exception registers; in the cache timing the cache model a write to its address array changes;
   the RAM a DMA it started wrote). Around each such access the recording bus fills R0-R15, PR, GBR, MACH, MACL and
   SR's T, S, Q and M with a pattern and puts them back after: a device that read one would act differently from the
   runner's `Machine` beside the check (below), and one that wrote one is caught there and then. So is a device access
   other than to the DMA controller that writes RAM. Plain RAM and ROM are read and written live.
2. The CPU and the RAM the interpreter's run wrote are put back and the **translated block** runs from the same state,
   the bus replaying the recording: each device access must be the same, in the same order, at the same cycle and PC;
   reads get the recorded values and devices' effects (a DMA's writes included) are applied again, so nothing reaches
   the board twice. Instruction fetches and the code model's reads are not the program's and are served from plain
   memory.
3. Every register (R0-R15, the banks, SR, PR, GBR, VBR, MACH, MACL, SSR, SPC, SGR, DBR, the delay slot), the cycle
   count, the slice, the interrupt state, and in the cache timing the recompiler model's state (`pending_`, `drc_pc_`,
   the code position) and the cache model are compared, as are the number of device accesses, whether the slice ended,
   and every 4 KB page of work RAM either run wrote, byte for byte. A run that stopped early (an interrupt pending, a
   written instruction, a link the engine refused) is compared with the interpreter run again on the same recording
   for as many instructions.
4. Play goes on from the interpreter's state. A cache-timing run that compiled the code model compares both runs
   against the model as it was before. The checker does not move the engine's epoch itself (but after a difference,
   or a run timed with `--time-every`): after a full run the machine code's own writes left the engine's marks as in
   play; after a run that stopped early it marks only the blocks over the bytes the interpreter's instructions past
   the stop changed, and those the interpreter's runs translated. So a write over code the engine failed to see is
   trusted as long as play would trust it, and caught when that block next runs.

The scenarios never write over code they have run, so the check also plays its own small SH-3 programs that do
(`written_over.cpp`, assembled there, no ROM bytes): one whose block writes over its own next instruction, one whose
subroutine writes over the code of the block that called it, and one that has the DMA controller copy new
instructions over a block. Each runs for a few frames through the proof above; each pass checks that it ran the
instruction just written (a count of errors in RAM, which must stay 0), and its blocks must have been translated
again at least half as often as it rewrote them.

The scenarios run the forms the games use, and only on the PC they are played on. `--forms` (`every_form.cpp`, no ROM
bytes) runs every SH-3 integer instruction the translator makes machine code for, and those it hands to the
interpreter, each in 4 short pieces with other registers, immediates and displacements, its address registers in a
scratch area (cached and uncached), its operands loaded from 16 words a random-number generator fills anew each pass,
T from one of them; besides, every branch with other instructions in its delay slot, delay loops that branch to their
own start, and long pieces of random register-only instructions over all 16 registers. A loop runs the pieces in turn
through a table (each piece ends with a JMP back to it), 8 frames by default; it must make two whole passes at the
least. Both programs need no ROM set: with no `--rom-dir` the board holds blank ROMs, which they never read (they run
from work RAM). So the CI workflow runs them on every system after the build (`packaging/recomp_check.py`): the
machine code made and proven on x86-64 and, on GitHub's Mac, on arm64 (findings.md, "What has run on a Mac").

The first difference stops the check: it names the timing, the block (address and opcodes, handed ones marked), how
far it got and what differs, then finds where: the block alone, then with 1, 2, ... links, names the first chain that
differs (so the last block linked to, or its link, is at fault); within a block alone it translates the block cut
shorter and compares again: the shortest cut that differs ends at the first instruction that differs; when every
shorter cut agrees, it is the block's last instruction, or its closing branch and delay slot (named together, as no
cut separates them). Beside it the headless
runner's own `Machine` plays the same inputs, and the CPU and work RAM of the two must be alike at the end of every
frame: that proves the check's copies of the machine's loops (`stepper.cpp`, `play_machine.cpp`, `drc_ops.cpp`) are
the machine's.

Run it over everything with

    uv run python runner/recomp/check_blocks.py [--only SCENARIO ...] [--timing interpreter|cache] [--frames N]

which plays each scenario of `scenarios/` in both timings, and the programs that write over code and the one that runs
every form in both, at most 8
at once, each holding one of the machine's slots (`tools/ibtools/slots.py`), at low priority. A scenario is proven in
pieces of 3000 frames side by side (`--check-from`): the piece from frame A plays the frames before A on the
interpreter's loops alone, still compared with the runner's `Machine` every frame, and proves every block run from A
on.

`ibara-recomp-check --speed` plays a scenario on the recompiler (with links as long as they go, as play has them) and
on the plain interpreter and gives both speeds; `--profile` adds where each play's CPU time went (the thread's
instruction pointer sampled every millisecond, each sample weighed by the cycles the thread ran since the last). With
`--time-every 64` one checked run in 64 is also timed again on its recording, interpreter against machine code (the
block-only measure); the proof leaves it off, as each timed run moves the epoch on.
Results are in `docs/notes/findings.md`, "The recompiler's blocks" and "The recompiler made fast".
