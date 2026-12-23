// The translator: a block of SH-3 code made into machine code with SLJIT (README.md says what a block promises).
//
// A block starts at any PC outside a delay slot and runs to a branch and its delay slot, or to a length limit, or up
// to an instruction it leaves to the interpreter's loop (RTE, TRAPA, SLEEP, LDC SR, LDC.L SR and opcodes MAME's
// recompiler calls illegal). Every other instruction is either translated or handed to the interpreter's body
// (Sh3::execute_one) from inside the block, one instruction at a time; the block counts which.
//
// Inside a block the SH-3 registers it uses most are held in host registers, loaded at their first use and written
// back at every exit, before every instruction handed to the interpreter and before any call that may look at them;
// they stay in host registers across an access that reaches a device, which never reads them (README.md). Work RAM is
// read and written by the machine code itself, by the same rules as Sh3Bus::Direct; everything else is a call into the
// interpreter's accessors. A block that ends at a known next block jumps straight to it (a link) while the slice, the
// interrupts and the code model allow.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "sh3.h"

namespace ibara::recomp {

class ExecMemory;
class Engine;

// Where code can be read from without anything noticing the read: plain ROM and RAM, as the bus maps them.
class CodeMemory {
 public:
  virtual ~CodeMemory() = default;
  // The bytes at physical address `phys` (big-endian, as the CPU sees them), if the two bytes there are plain
  // memory; `writable` says whether the program can write them.
  virtual const uint8_t *code(uint32_t phys, bool &writable) const = 0;
};

// The CV1000's: program ROM at 0 (4 MB, the ROM repeated), work RAM at 0x0C000000, except the 8 bytes the game's
// idle-loop speedup watches (cv1k_bus.h), whose read spins the CPU.
class Cv1kCodeMemory final : public CodeMemory {
 public:
  Cv1kCodeMemory(const std::vector<uint8_t> &rom, const std::vector<uint8_t> &ram, uint32_t idle_ram)
      : rom_(rom), ram_(ram), idle_ram_(idle_ram) {}
  const uint8_t *code(uint32_t phys, bool &writable) const override;

 private:
  const std::vector<uint8_t> &rom_;
  const std::vector<uint8_t> &ram_;
  uint32_t idle_ram_;
};

struct Block;

// The engine's one context, at a fixed address that the machine code reads and writes directly.
struct BlockContext {
  Sh3 *cpu = nullptr;
  Engine *engine = nullptr;
  uint64_t gen = 0;           // in: the block table's and the code model's generation (a link through the hash table)
  uint64_t gen_table = 0;     // in: the block table's alone (any other link: its target does not depend on the model)
  uint64_t epoch = 1;         // a block from RAM runs unchecked while its `checked` equals this (Engine, "RAM checks")
  uint32_t budget = 0;        // in: links this run may still take (the proof bounds a chain; play does not)
  uint32_t code_written = 0;  // a write changed the running block's own code: it leaves before its next instruction
  uint32_t at = 0;            // out, cache timing: run_until_cache's `at` where the run stopped
  uint32_t executed = 0;      // out: instructions run to their end in the last block of the run
  uint32_t exit = 0;          // out: Exit
  uint32_t links = 0;         // out: blocks entered by a link (Engine::run_block: what the budget lost)
  uint64_t linked = 0;        // out: instructions run in the blocks before the last
  uint64_t jump_hits = 0;     // out: links the machine code found in the engine's jump cache itself
  Block *block = nullptr;     // in and out: the block running (the last of the run)
  uint32_t addr = 0;          // the machine code's own: an access's address kept across a call
};

enum Exit : uint32_t {
  kExitNext = 0,      // at an instruction's start: the next instruction runs as it would have anyway
  kExitSlice = 1,     // cache timing: run_until_cache returns here
  kExitJump = 2,      // cache timing: the pass ends with the jump through the hash table (Stepper::complete_jump)
  kExitValidate = 3,  // cache timing: the pass ends with the check of the head reached (Stepper::complete_validate)
  kExitIrq = 4,       // interpreter timing: the block took an interrupt after its last instruction (check_pending_irq)
};

// How a block's exit reaches the next block: what the engine would do there before it looked the block up.
enum LinkKind : uint8_t {
  kLinkNext,      // nothing (interpreter timing, or the cache timing's next instruction in its sequence)
  kLinkJump,      // the cache timing's jump through the hash table
  kLinkValidate,  // the cache timing's check of the sequence head reached
};

// A link cell: one per exit that can go straight to the next block, in plain memory beside the block. The machine
// code trusts it while `gen` equals the context's (no block forgotten since it was filled, and for a link through the
// cache timing's hash table no code compiled into the model either) and `*valid` equals the context's epoch (the
// target's RAM is as translated); otherwise it calls Engine::link, which fills it again or says that the engine must
// take over.
struct Link {
  uint64_t gen = 0;  // 0: empty
  const void *body = nullptr;
  Block *to = nullptr;
  const uint64_t *valid = nullptr;
  uint32_t pc = 0;  // the target, for an exit whose target is a register: the one last resolved
  uint32_t at = 0;  // cache timing: the code model's position at the target
  uint8_t kind = kLinkNext;
  bool dynamic = false;  // the target comes from a register
};

using BlockCode = void (*)(BlockContext *);

struct Block {
  static constexpr uint32_t kMaxLinks = 4;
  uint32_t pc = 0;    // its first instruction's address as the CPU has it (a P1 and a P2 address are two blocks)
  uint32_t phys = 0;  // the same, masked to 29 bits
  uint32_t bytes = 0;
  uint32_t at = 0;  // cache timing: the code model's position at its first instruction (a block per position)
  bool cache_timing = false;
  bool writable = false;          // in RAM: checked against `copy` before it runs unchecked
  const uint8_t *host = nullptr;  // its code as memory holds it
  std::vector<uint8_t> copy;      // its code as it was translated
  BlockCode code = nullptr;       // null: no block starts here (the interpreter runs the first instruction)
  const void *body = nullptr;     // where a link from another block enters (after the function's prologue)
  uint16_t count = 0;             // instructions, the delay slot included
  uint16_t translated = 0;        // of those, translated; the rest are handed to the interpreter's body
  std::vector<uint8_t> handed;    // 1 for each instruction handed to the interpreter's body, in order
  std::vector<uint16_t> ops;      // the instructions, in order
  uint64_t checked = 0;           // the context's epoch when its RAM was last found as translated (0: never)
  std::unique_ptr<Link[]> links = std::make_unique<Link[]>(kMaxLinks);
  uint32_t link_count = 0;
  uint64_t runs = 0;  // runs the engine started here (not counting links into it)
};

// What the machine code needs to know about the machine it runs in.
// The engine's jump cache (Engine::link): what a link cell holds, for many targets found by their PC alone (a jump
// through the code model's hash table; in the interpreter timing a register's target), by target. Trusted on a cell's
// terms: `gen` the context's generation for such a link, then `*valid` its epoch. The machine code reads it too.
struct JumpEntry {
  uint64_t gen = 0;  // 0: empty
  uint32_t pc = 0;
  Block *block = nullptr;
  const uint64_t *valid = nullptr;
  const void *body = nullptr;
  uint64_t pad[3] = {};
};
static_assert(sizeof(JumpEntry) == 64);
constexpr uint32_t kJumpEntries = 4096;
inline uint32_t jump_index(uint32_t pc) { return (pc >> 1) & (kJumpEntries - 1); }

struct TranslatorEnv {
  BlockContext *ctx = nullptr;
  const uint8_t *code_map = nullptr;  // a byte per kCodeRegion bytes of RAM: non-zero where a block's code lies
  Sh3Bus::Direct direct;              // the plain memory the machine code reaches itself
  bool inline_cache = false;          // the cache model's layout was checked (cache_layout.h): its hits are inline
  const JumpEntry *jumps = nullptr;   // the engine's jump cache, kJumpEntries of them
};

// Whether an instruction can write memory (Sh3's bodies): all but those known only to read or touch registers.
bool may_write(uint16_t op);

// The only device registers whose write can change work RAM: the on-chip DMAC's (SAR0 to DMAOR; a write to CHCR or
// DMAOR starts a transfer, Sh7709sOnChip::dma_transfer). A write anywhere else outside RAM leaves RAM alone, which
// ibara-recomp-check proves of every device access it records (ProbeBus).
constexpr uint32_t kDmacFirst = 0x04000020, kDmacEnd = 0x04000070;
inline bool may_reach_ram(uint32_t phys) { return phys - kDmacFirst < kDmacEnd - kDmacFirst; }

// The code map's granularity: a write by machine code into a region that holds a block's code calls the engine.
constexpr uint32_t kCodeRegionShift = 7;

class Translator {
 public:
  Translator(ExecMemory &memory, const CodeMemory &code, const TranslatorEnv &env)
      : memory_(memory), code_(code), env_(env) {}
  // The block at `pc` for the CPU's timing (and, in the cache timing, the code model's position `at`, which must be
  // at `pc`); a Block with no code when none starts there; null when the code memory is full (forget every block,
  // reset it and ask again).
  static constexpr int kMaxInstructions = 64;
  // `limit` instructions at most (a delayed branch's slot may make it one more); ibara-recomp-check shortens a block
  // that differs from the interpreter to find the first instruction that does.
  std::unique_ptr<Block> translate(Sh3 &cpu, uint32_t pc, uint32_t at, int limit = kMaxInstructions);

 private:
  ExecMemory &memory_;
  const CodeMemory &code_;
  const TranslatorEnv &env_;
};

}  // namespace ibara::recomp
