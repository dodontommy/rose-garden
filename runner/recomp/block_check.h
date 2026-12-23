// ibara-recomp-check's proof of a block (README.md, "The proof"): the interpreter runs the block's instructions from
// the CPU's state on the live board while the bus records every access; then the CPU goes back to that state and the
// translated block runs on the recording; every register, the cycle count and each access in order must be the
// interpreter's. The machine then goes on from the interpreter's state, so the play is the interpreter's.
#pragma once
#include <cstdint>
#include <optional>
#include <string>

#include "engine.h"
#include "probe_bus.h"
#include "sh3_access.h"

namespace ibara::recomp {

// Everything in the CPU that decides what it does next, and the recompiler model's position.
struct CpuSnap {
  Sh3Access::State s;
  uint64_t cycles = 0, slice_start = 0;
  bool running = false, reported_unimplemented = false;
  int slice_budget = 0;
  DeviceSide side;
  int pending = 0;
  uint32_t drc_pc = 0, arg0 = 0, at = 0;
  uint8_t slot_update = 0;
  bool no_penalty = false, interpreter_body = false;
  bool has_cache = false, has_at = false;
  Sh7709sCache cache;
  const Sh7709sCache *live = nullptr;  // taken without a copy: the CPU's own cache model, compared where it is

  // `copy_cache` false: the cache model is not copied but looked at in the CPU (for a snapshot compared at once).
  void take(Sh3 &cpu, const Stepper *stepper, bool copy_cache = true);
  // `with_cache` false: everything but the cache model (which the caller knows to be alike already).
  void give(Sh3 &cpu, Stepper *stepper, bool with_cache = true) const;
  // The first field that differs, with both values ("R3: interpreter 00000001, block 00000002"), or empty.
  std::string differs(const CpuSnap &interpreter) const;
};

class BlockChecker final : public BlockRunner {
 public:
  BlockChecker(Engine &engine, ProbeBus &bus);
  Result run(Engine &engine, Block &block) override;

  // Check one run in `every` once a block has been checked `first` times (1: every run).
  void set_sampling(uint64_t first, uint64_t every) {
    first_ = first;
    every_ = every;
  }
  // Time one checked run in `every` on the recording, interpreter against machine code (0: never).
  void set_timing(uint64_t every) { time_every_ = every; }

  const std::string &first_difference() const { return first_difference_; }
  uint64_t checked() const { return checked_; }
  uint64_t checked_instructions() const { return checked_instructions_; }
  uint64_t unchecked() const { return unchecked_; }
  // Block-only speed: instructions and nanoseconds, the interpreter's loop and the machine code, on the same runs.
  uint64_t timed_instructions() const { return timed_instructions_; }
  uint64_t interpreter_ns() const { return interpreter_ns_; }
  uint64_t block_ns() const { return block_ns_; }

 private:
  struct Reference {
    uint32_t steps = 0;
    bool slice_end = false;
    size_t accesses = 0;  // the bus accesses it made (set by the caller, from the recording or the replay)
  };
  Reference reference(const Block &block, uint32_t limit);
  // The translated block from the CPU's state, on the recording, and what the engine does after it.
  BlockContext translated(Block &block, bool &slice_end);
  std::string compare(Block &block, const CpuSnap &start, const Reference &ref, const CpuSnap &after,
                      uint32_t &executed);
  std::string locate(const Block &block, const CpuSnap &start, uint32_t executed, const std::string &found);
  void time_runs(Block &block, const CpuSnap &start, uint32_t steps);

  Engine &engine_;
  ProbeBus &bus_;
  Sh3 &cpu_;
  bool armed_ = false;
  std::optional<ShDrcCode> code_before_;  // the code model before the reference compiled into it
  uint64_t first_ = 1, every_ = 1, time_every_ = 0;
  uint64_t checked_ = 0, checked_instructions_ = 0, unchecked_ = 0, timed_ = 0;
  uint64_t timed_instructions_ = 0, interpreter_ns_ = 0, block_ns_ = 0;
  std::string first_difference_;
  // Kept from run to run: a snapshot holds the cache model's 8 KB, so making one is not free.
  CpuSnap start_, after_, got_, again_;
};

}  // namespace ibara::recomp
