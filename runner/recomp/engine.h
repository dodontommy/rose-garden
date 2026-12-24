// The recompiler's CPU loop: Sh3::run_until with translated blocks where they can run, and the interpreter's loop one
// instruction at a time for the rest (README.md). The machine runs it through machine_engine.h; ibara-recomp-check
// proves it block by block.
//
// RAM checks. A block from work RAM runs only while RAM holds the bytes it was translated from. Rather than compare
// them before every run, the engine keeps an epoch: a block whose `checked` equals the context's epoch was found alike
// since anything that could have changed its bytes unseen, and runs at once; otherwise its bytes are compared first.
// What moves the epoch on (every RAM block is compared again before its next run): a write to the DMA controller's
// registers (may_reach_ram: the only device writes that can start a DMA into RAM), an instruction handed to the
// interpreter that may write, an instruction the interpreter's loop runs outside a block that may write (may_write),
// and ram_changed() from whoever writes RAM outside the CPU (a state load, a poke). A write the machine code itself
// makes into RAM, or makes through the bus into RAM, looks at a map of the regions holding blocks' code
// (kCodeRegionShift) and, where one is, marks the blocks it covers (their `checked` is cleared) and stops the running
// block before its next instruction if it was its own.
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
  // `direct`: the board's plain memory (Sh3Bus::Direct), which the machine code reads and writes itself.
  Engine(Sh3 &cpu, const CodeMemory &code, const Sh3Bus::Direct &direct);
  Engine(const Engine &) = delete;
  Engine &operator=(const Engine &) = delete;

  // Whether executable memory is there (ExecMemory::available); without it every instruction is the interpreter's.
  bool available() const { return memory_.available(); }

  // Sh3::run_until, the same instructions at the same cycles.
  void run_until(uint64_t target);

  // The block at `pc` (and, in the cache timing, the code model's position `at`; 0 in the interpreter timing),
  // translated now if need be, and again if the RAM it came from changed.
  Block *block_at(uint32_t pc, uint32_t at);
  // The block a run may go on to at (`pc`, `at`) by a link: found, or translated when the code memory has room (no
  // block is ever forgotten here). Null when there is none with code. Its RAM is not compared (ram_same does that).
  Block *next_block(uint32_t pc, uint32_t at);
  // Whether RAM still holds a block's bytes as translated.
  static bool ram_same(const Block &b);
  // Runs a block's code from the CPU's state, and the blocks it links to; the context says where it stopped.
  const BlockContext &run_block(Block &block);
  // What the interpreter's loop does after the instruction a run stopped at (an interrupt it takes, the cache
  // timing's jump or check). True when the slice ends there.
  bool finish(const BlockContext &ctx);
  // Play's bound on the time spent translating (README.md, "In the machine"): from now until the next call, at most
  // `ns` nanoseconds of translating (0, the default: no bound). Once they are spent no block is translated: the code
  // not yet translated runs on the interpreter's loop (the same instructions at the same cycles) until the bound is
  // given again.
  void set_translate_budget(uint64_t ns) {
    budget_ns_ = ns;
    spent_ns_ = 0;
  }
  bool may_translate() const { return budget_ns_ == 0 || spent_ns_ < budget_ns_; }
  // The links a run may take (0: none). Unbounded by default; the proof bounds them.
  void set_link_budget(uint32_t budget) { link_budget_ = budget; }
  static constexpr uint32_t kNoLinkBudget = 0xffffffffu;  // more than a slice can take

  // A block of at most `limit` instructions at (`pc`, `at`), kept by the caller (not entered in the engine's table).
  std::unique_ptr<Block> translate_alone(uint32_t pc, uint32_t at, int limit);

  // Work RAM was written outside the CPU: every block from RAM is compared before it next runs.
  void ram_changed() { ++ctx_.epoch; }
  // Work RAM at `phys` (`size` bytes) was written outside the CPU: only the blocks whose code it covers are compared
  // before they next run.
  void ram_written(uint32_t phys, uint32_t size);
  // Every block is forgotten (the CPU's state was loaded, or the code memory is full).
  void forget_all();
  // The code model cut back to `size` entries (Machine::quick_load): the blocks made from entries past it go; the
  // others were made from entries that are as they were. Every link is looked up again (the hash table went back).
  void code_cut(size_t size);

  Stepper &stepper() { return stepper_; }
  Sh3 &cpu() { return cpu_; }
  const Sh3Bus::Direct &direct() const { return env_.direct; }
  void set_block_runner(BlockRunner *runner) { runner_ = runner; }
  // Without blocks every instruction goes through the stepper (to prove the stepper alone against the machine).
  void set_blocks(bool on) { blocks_on_ = on; }

  // ---- What the machine code calls (translator.cpp) ----
  // A write into RAM at `phys` (masked to 29 bits) where the code map shows a block's code.
  void code_write(uint32_t phys, uint32_t size);
  // A write that reached a device, or a handed instruction that may write: anything may have changed.
  void device_write();
  // An instruction a block handed to the interpreter's body.
  void count_handed(uint16_t op);
  // The next block for a link cell that does not hold it: its body (the cell filled), or null for the engine to go on.
  const void *link(Link &cell, uint32_t pc);
  // The cell made to hold block `b` (the target `pc`) for this run's generation; its body.
  const void *fill(Link &cell, Block *b, uint32_t pc);

  struct Stats {
    uint64_t blocks = 0;              // blocks translated
    uint64_t ram_blocks = 0;          // of those, from work RAM
    uint64_t block_instructions = 0;  // their instructions
    uint64_t block_handed = 0;        // of those, handed to the interpreter's body
    uint64_t retranslated = 0;        // blocks translated again after their RAM changed
    uint64_t ram_checks = 0;          // times a block from RAM was compared with its copy before it ran
    uint64_t ram_check_bytes = 0;     // the bytes those compared
    uint64_t code_writes = 0;         // writes the machine code made itself into a region holding code
    uint64_t flushes = 0;             // times the code memory filled and every block was forgotten
    uint64_t translate_ns = 0;        // time spent translating
    uint64_t deferred = 0;            // times a block was not translated because the budget was spent
    uint64_t runs = 0;                // runs the engine started
    uint64_t links = 0;               // blocks entered by a link from another, inside those runs
    uint64_t link_lookups = 0;        // links that asked the engine (Engine::link) rather than finding their cell full
    uint64_t link_dynamic = 0;        // of those that found a block, links to a register's target
    uint64_t link_jump_cache = 0;     // links the jump cache answered (the machine code's own reads, and Engine::link's)
    uint64_t run_translated = 0;      // instructions run as translated code
    uint64_t run_handed = 0;          // instructions run by the interpreter's body from inside a block
    uint64_t stepped = 0;             // instructions run by the interpreter's loop, outside any block
  };
  const Stats &stats() const { return stats_; }
  Stats &stats() { return stats_; }
  // The executable memory its blocks take now.
  size_t code_bytes() const { return memory_.used(); }
  // Counts, by opcode, the instructions run from blocks that were handed to the interpreter (none when null).
  void set_handed_count(std::vector<uint64_t> *by_opcode) { handed_ops_ = by_opcode; }
  std::vector<uint64_t> *handed_count() const { return handed_ops_; }

 private:
  static uint64_t key(uint32_t pc, uint32_t at) { return (uint64_t{at} << 32) | pc; }
  Block *insert(std::unique_ptr<Block> made);
  void erase(uint64_t k);
  std::unique_ptr<Block> translate(uint32_t pc, uint32_t at, int limit);
  void check_model();
  // Whether the instruction the interpreter's loop runs next may write memory (unknown: yes).
  bool next_may_write() const;
  void run_interpreter_timing();
  void run_cache_timing();
  // The block the engine looks up at a run's start, or null: the hot table in front of blocks_.
  struct Hot {
    uint64_t key = ~uint64_t{0};
    Block *block = nullptr;
  };
  static constexpr size_t kHotSize = 4096;
  static size_t hot_index(uint64_t k) { return static_cast<size_t>((k * 0x9E3779B97F4A7C15ull) >> 52); }

  Sh3 &cpu_;
  const CodeMemory &code_;
  BlockContext ctx_;
  std::vector<uint8_t> code_map_;                 // a byte per 1 << kCodeRegionShift bytes of RAM: 1 where code lies
  std::vector<std::vector<Block *>> region_blocks_;  // the blocks whose code lies in each region
  TranslatorEnv env_;
  ExecMemory memory_;
  Translator translator_;
  Stepper stepper_;
  std::unordered_map<uint64_t, std::unique_ptr<Block>> blocks_;
  std::vector<Hot> hot_;
  // The jump cache (JumpEntry, translator.h): a link to a register's target (RTS, JSR @Rn) changes target often, and
  // its cell holds one.
  std::vector<JumpEntry> jumps_;
  uint32_t table_gen_ = 1;  // moves on whenever a block is forgotten (links found before are not trusted)
  size_t model_size_ = 0;   // the code model's size when last seen (smaller: it was reset)
  bool blocks_cache_timing_ = false;
  // The keys of the blocks made since the last code_cut or forget_all; past kMadeKept, none (every block looked at).
  static constexpr size_t kMadeKept = 65536;
  std::vector<uint64_t> made_since_cut_;
  bool made_overflowed_ = false;
  BlockRunner *runner_ = nullptr;
  bool blocks_on_ = true;
  uint32_t link_budget_ = kNoLinkBudget;
  uint64_t budget_ns_ = 0, spent_ns_ = 0;  // set_translate_budget
  std::vector<uint64_t> *handed_ops_ = nullptr;
  Stats stats_;
};

}  // namespace ibara::recomp
