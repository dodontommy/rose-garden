// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// The interpreter one instruction at a time: the bodies of runner/sh3.cpp's two loops (Sh3::run_until, and
// Sh3::run_until_cache for the cache timing), split so the recompiler can run a translated block between two
// instructions and the interpreter for the rest. The instructions themselves are sh3.cpp's own (execute_one and
// what it calls); only the loops' few lines around them are written out again here, line for line. ibara-recomp-check
// proves the two alike: it plays every scenario on this stepper and on the machine's own loops side by side and
// compares the CPU at the end of every frame.
#pragma once
#include <cstdint>
#include <functional>

#include "sh3.h"

namespace ibara::recomp {

class Stepper {
 public:
  explicit Stepper(Sh3 &cpu) : cpu_(cpu) {}

  // While a read the CPU makes is not one the program asked for (an instruction fetch, or the recompiler model's
  // reads of code in the cache timing), `*flag` is true; a recording bus can tell those apart. Null for none.
  void set_fetch_flag(bool *flag) { fetching_ = flag; }
  // Called once before the cache timing's code model compiles (ShDrcCode::compile), so a checker can keep the model
  // as it was before. Empty for none.
  void set_before_compile(std::function<void()> f) { before_compile_ = std::move(f); }

  // Interpreter timing: one pass of Sh3::run_until's loop, without the loop's test of icount.
  void step();

  // Cache timing: run_until_cache up to its loop (a delay slot left by a save state, the entry point's interrupt
  // check and the jump to the code for the PC).
  void begin_cache();
  // One pass of run_until_cache's loop. True when run_until_cache would return there (the slice is over).
  bool step_cache();
  // What a pass of the loop ends with, for a translated block that ended there: the jump through the hash table to
  // the code for the PC (hashjmp), and the check that the code at the sequence head `at` is still what was compiled.
  void complete_jump() { at_ = jump(); }
  void complete_validate();
  // The same two without compiling, for a block that goes straight on to the next (Engine::link): the code for `pc`
  // through the hash table, if it is there and its head still holds what was compiled; whether the head at `at` does.
  // False where the interpreter's loop would compile (the block leaves and the engine finishes the pass).
  bool try_jump(uint32_t pc, uint32_t &at);
  bool valid_at(uint32_t at);

  // Where the generated code is (run_until_cache's `at`): the instruction about to run, outside a delay slot.
  uint32_t at() const { return at_; }
  void set_at(uint32_t at) { at_ = at; }

 private:
  uint16_t fetch(uint32_t pc);
  uint32_t jump();
  uint32_t nocode();

  Sh3 &cpu_;
  bool *fetching_ = nullptr;
  std::function<void()> before_compile_;
  uint32_t at_ = 0;
};

}  // namespace ibara::recomp
