// ibara-recomp-check's proof of a block (README.md, "The proof"): the interpreter runs the block's instructions from
// the CPU's state on the live board while the bus records every device access; then the CPU and work RAM go back to
// that state and the translated block runs on the recording; every register, the cycle count, each device access in
// order and every byte of RAM either run wrote must be the interpreter's. A run goes on through the blocks the
// translated code links to, and the interpreter's follows the same blocks. The machine then goes on from the
// interpreter's state, so the play is the interpreter's.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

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
  // The links one checked run may take (the interpreter's run follows as many blocks).
  static constexpr uint32_t kChainBudget = 16;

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
  uint64_t checked_links() const { return checked_links_; }
  uint64_t unchecked() const { return unchecked_; }
  // Block-only speed: instructions and nanoseconds, the interpreter's loop and the machine code, on the same runs.
  uint64_t timed_instructions() const { return timed_instructions_; }
  uint64_t interpreter_ns() const { return interpreter_ns_; }
  uint64_t block_ns() const { return block_ns_; }
  // The checker's own moves of the engine's epoch (after a difference, or a timed run: never otherwise), and the
  // ranges of RAM it marked after runs the machine code stopped early (unseen_writes).
  uint64_t epoch_moves() const { return epoch_moves_; }
  uint64_t unseen_marks() const { return unseen_marks_; }

 private:
  static constexpr uint32_t kPageShift = Sh3Bus::kRamPageShift, kPage = 1u << kPageShift;
  static constexpr uint32_t kRamPages = 0x800000u >> kPageShift;  // the CV1000's 8 MB of work RAM

  struct Reference {
    uint32_t steps = 0;
    bool slice_end = false;
    size_t accesses = 0;  // the device accesses it made (set by the caller, from the recording or the replay)
  };
  // Pages of work RAM as one run left them.
  struct Pages {
    std::vector<int32_t> index;
    std::vector<uint32_t> list;
    std::vector<uint8_t> data;
    void clear();
    void add(uint32_t page, const uint8_t *from);
    const uint8_t *get(uint32_t page) const;
  };
  // The interpreter from the CPU's state through `block` and the blocks a link would reach after it (`budget` at
  // most), `limit` instructions at most.
  Reference reference(const Block &block, uint32_t limit, uint32_t budget);
  // The translated block from the CPU's state, on the recording, and what the engine does after it.
  BlockContext translated(Block &block, bool &slice_end);
  // RAM must be as at the start (`shadow_`, no page flagged) on entry. `want_ram`: the pages the interpreter's run
  // wrote, as it left them.
  std::string compare(Block &block, const CpuSnap &start, const Reference &ref, const CpuSnap &after,
                      uint32_t &executed, uint32_t budget, const Pages &want_ram);
  // The interpreter, then the translated block, from `start` on the recording, compared (for locate).
  std::string try_cut(Block &block, const CpuSnap &start, uint32_t budget);
  std::string locate(Block &block, const CpuSnap &start, uint32_t executed, const std::string &found);
  void time_runs(Block &block, const CpuSnap &start, uint32_t steps);
  void unseen_writes();

  // Work RAM: the shadow holds it as at the check's start; the board's flags show the pages written since.
  void sync_shadow();
  void collect_flagged(Pages *into);
  void ram_to_start();
  void ram_to_after();
  std::string ram_differs(const Pages &got, const Pages &want) const;

  Engine &engine_;
  ProbeBus &bus_;
  Sh3 &cpu_;
  bool armed_ = false;
  std::optional<ShDrcCode> code_before_;  // the code model before the reference compiled into it
  uint64_t first_ = 1, every_ = 1, time_every_ = 0;
  uint64_t checked_ = 0, checked_instructions_ = 0, checked_links_ = 0, unchecked_ = 0, timed_ = 0;
  uint64_t timed_instructions_ = 0, interpreter_ns_ = 0, block_ns_ = 0;
  uint64_t epoch_moves_ = 0, unseen_marks_ = 0;
  std::vector<Block *> made_;  // the blocks the interpreter's runs of this check translated
  std::string first_difference_;
  // Kept from run to run: a snapshot holds the cache model's 8 KB, so making one is not free.
  CpuSnap start_, after_, got_, again_;
  std::vector<uint8_t> shadow_;
  std::vector<uint8_t> touched_;       // a flag per page written by any run of this check
  std::vector<uint32_t> touched_list_;
  Pages after_ram_, got_ram_, again_ram_, cut_ram_;
};

}  // namespace ibara::recomp
