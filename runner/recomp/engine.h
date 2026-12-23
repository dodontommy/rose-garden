// The recompiler's CPU loop: Sh3::run_until with translated blocks where they can run, and the interpreter's loop one
// instruction at a time for the rest (README.md). ibara-recomp-check is its only user so far; the machine still runs
// the interpreter.
#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "exec_memory.h"
#include "sh3.h"
#include "stepper.h"
#include "translator.h"

namespace ibara::recomp {

class Engine;

// Runs a block in the engine's place (ibara-recomp-check's proof). It leaves the CPU at an instruction's start after
// `steps` whole passes of the interpreter's loop, and says whether the slice ended there.
class BlockRunner {
 public:
  virtual ~BlockRunner() = default;
  struct Result {
    uint32_t steps = 0;
    bool slice_end = false;
  };
  virtual Result run(Engine &engine, Block &block) = 0;
};

class Engine {
 public:
  Engine(Sh3 &cpu, const CodeMemory &code);

  // Whether executable memory is there (ExecMemory::available); without it every instruction is the interpreter's.
  bool available() const { return memory_.available(); }

  // Sh3::run_until, the same instructions at the same cycles.
  void run_until(uint64_t target);

  // The block at `pc` for the CPU's timing, translated now if need be (and again if the RAM it came from changed).
  Block *block_at(uint32_t pc);
  // Runs a block's code from the CPU's state; the context says where it stopped.
  void run_block(Block &block, BlockContext &ctx);
  // What the interpreter's loop does after the instruction a block stopped at (an interrupt it takes, the cache
  // timing's jump or check). True when the slice ends there.
  bool finish(const BlockContext &ctx);

  // A block of at most `limit` instructions at `pc`, kept by the caller (not entered in the engine's table).
  std::unique_ptr<Block> translate_alone(uint32_t pc, int limit) { return translator_.translate(cpu_, pc, limit); }

  Stepper &stepper() { return stepper_; }
  Sh3 &cpu() { return cpu_; }
  void set_block_runner(BlockRunner *runner) { runner_ = runner; }
  // Without blocks every instruction goes through the stepper (to prove the stepper alone against the machine).
  void set_blocks(bool on) { blocks_on_ = on; }

  struct Stats {
    uint64_t blocks = 0;              // blocks translated
    uint64_t ram_blocks = 0;          // of those, from work RAM
    uint64_t block_instructions = 0;  // their instructions
    uint64_t block_handed = 0;        // of those, handed to the interpreter's body
    uint64_t retranslated = 0;        // blocks translated again after their RAM changed
    uint64_t ram_checks = 0;          // times a block from RAM was compared with its copy before it ran
    uint64_t ram_check_bytes = 0;     // the bytes those compared
    uint64_t flushes = 0;             // times the code memory filled and every block was forgotten
    uint64_t translate_ns = 0;        // time spent translating
    uint64_t runs = 0;                // blocks run
    uint64_t run_translated = 0;      // instructions run as translated code
    uint64_t run_handed = 0;          // instructions run by the interpreter's body from inside a block
    uint64_t stepped = 0;             // instructions run by the interpreter's loop, outside any block
  };
  const Stats &stats() const { return stats_; }
  Stats &stats() { return stats_; }
  // Instructions handed to the interpreter among the first `executed` of a block.
  static uint32_t handed_in(const Block &block, uint32_t executed);
  // Counts, by opcode, the instructions run from blocks that were handed to the interpreter (none when null).
  void set_handed_count(std::vector<uint64_t> *by_opcode) { handed_ops_ = by_opcode; }
  std::vector<uint64_t> *handed_count() const { return handed_ops_; }
  void count_handed(const Block &block, uint32_t executed);

 private:
  void run_interpreter_timing();
  void run_cache_timing();
  void forget_all();

  Sh3 &cpu_;
  ExecMemory memory_;
  Translator translator_;
  Stepper stepper_;
  std::unordered_map<uint32_t, std::unique_ptr<Block>> blocks_;
  bool blocks_cache_timing_ = false;
  BlockRunner *runner_ = nullptr;
  bool blocks_on_ = true;
  std::vector<uint64_t> *handed_ops_ = nullptr;
  Stats stats_;
};

}  // namespace ibara::recomp
