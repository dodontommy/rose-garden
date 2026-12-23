// The recompiler in the machine: ibara::Machine's CPU run by the Engine (engine.h) instead of Sh3::run_until, the same
// instructions at the same cycles (README.md, "In the machine"). ibara-headless --engine recomp and RoseGarden use it.
#pragma once

#include "machine.h"

namespace ibara::recomp {

// Puts the recompiler in the machine's CPU's place. False, and the machine left on the interpreter, where the system
// gives no executable memory (or the test switch refuses it: ExecMemory::set_refused).
bool use_recompiler(Machine &machine);

// Whether this system gives the recompiler executable memory now.
bool recompiler_available();

// The self-test's switch: while on, executable memory is refused, as a system without it refuses it.
void refuse_exec_memory(bool on);

}  // namespace ibara::recomp
