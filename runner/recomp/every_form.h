// ibara-recomp-check --forms: a made-up SH-3 program of the check's own (no ROM bytes) that runs every instruction
// form the translator makes machine code for, and the few it hands to the interpreter, each in several short pieces
// with other registers, immediates and displacements, under the proof. So the translator's machine code for every
// form is proven on any host with no ROM set: on arm64 (a Mac's Apple Silicon) as on x86-64.
//
// The program is a table of pieces and a loop that runs them in turn. Before each pass the loop fills 16 words of
// RAM from a random-number generator (values from 0 and -1 to the full 32 bits); each piece loads its operands from
// those, points its address registers into a scratch area (cached and uncached), sets T, runs its form, and jumps
// back to the loop. Besides one piece per form and register choice: every branch (BT, BF, BT/S, BF/S, BRA, BSR,
// BRAF, BSRF, JMP, JSR, RTS) with other instructions in its delay slot, delay loops that branch to their own start,
// and long pieces of random register-only instructions over all 16 registers. The proof compares every block run with
// the interpreter's; besides, the loop must have made at least two whole passes.
#pragma once
#include <cstdint>
#include <string>

#include "block_check.h"
#include "play_machine.h"

namespace ibara::recomp {

// Plays the program for `frames` frames on `play` (with the checker as the engine's block runner). Empty when all is
// well, else what went wrong; `report` gets what it ran.
std::string run_every_form(PlayMachine &play, BlockChecker &checker, uint64_t frames, std::string &report);

}  // namespace ibara::recomp
