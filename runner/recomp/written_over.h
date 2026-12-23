// ibara-recomp-check --written-over: three small SH-3 programs of the check's own (no ROM bytes), each poked into
// work RAM and run under the proof, that write over code the recompiler has translated:
//   - from inside a block, over an instruction later in the same block;
//   - from one block (a subroutine) over another (a subroutine called next);
//   - by the on-chip DMA, which a write to its registers starts, over a subroutine called next.
// Each program alternates the instruction it writes (MOV #1,R0 and MOV #2,R0), runs it, and counts an error in RAM
// when R0 is not what it wrote. The proof compares every block run with the interpreter as in a scenario; besides,
// each program must have run its loop, counted no error, and made the engine translate the code anew in at least half
// its loops.
#pragma once
#include <cstdint>
#include <string>

#include "block_check.h"
#include "play_machine.h"

namespace ibara::recomp {

// Plays each program for `frames` frames on `play` (with the checker as the engine's block runner). Empty when all
// is well, else what went wrong; `report` gets a line per program.
std::string run_written_over(PlayMachine &play, BlockChecker &checker, uint64_t frames, std::string &report);

}  // namespace ibara::recomp
