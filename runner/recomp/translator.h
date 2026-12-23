// The translator: a block of SH-3 code made into machine code with SLJIT (README.md says what a block promises).
//
// A block starts at any PC outside a delay slot and runs to a branch and its delay slot, or to a length limit, or up
// to an instruction it leaves to the interpreter's loop (RTE, TRAPA, SLEEP, LDC SR, LDC.L SR and opcodes MAME's
// recompiler calls illegal). Every other instruction is either translated or handed to the interpreter's body
// (Sh3::execute_one) from inside the block, one instruction at a time; the block counts which.
//
// The CPU's registers are never held in host registers across anything outside can see: every SH-3 register is read
// from and written to the CPU's own state as the instruction runs, and only icount, and in the cache timing the
// recompiler model's gathered cycles and code position, live in host registers between two calls, stored before
// each call and at every exit.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "sh3.h"

namespace ibara::recomp {

class ExecMemory;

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

// What a block's code gets and leaves.
struct BlockContext {
  Sh3 *cpu = nullptr;
  const void *descs = nullptr;  // cache timing: the code model's instructions (ShDrcCode::desc(0))
  uint32_t at = 0;              // cache timing: in and out, run_until_cache's `at`
  uint32_t executed = 0;        // out: instructions run to their end
  uint32_t exit = 0;            // out: Exit
  uint32_t code_written = 0;    // a write may have changed the block's own code: it leaves before the next one
  const struct Block *block = nullptr;
};

enum Exit : uint32_t {
  kExitNext = 0,      // at an instruction's start: the next instruction runs as it would have anyway
  kExitSlice = 1,     // cache timing: run_until_cache returns here
  kExitJump = 2,      // cache timing: the pass ends with the jump through the hash table (Stepper::complete_jump)
  kExitValidate = 3,  // cache timing: the pass ends with the check of the head reached (Stepper::complete_validate)
};

using BlockCode = void (*)(BlockContext *);

struct Block {
  uint32_t pc = 0;    // its first instruction's address as the CPU has it (a P1 and a P2 address are two blocks)
  uint32_t phys = 0;  // the same, masked to 29 bits
  uint32_t bytes = 0;
  bool cache_timing = false;
  bool writable = false;         // in RAM: checked against `copy` before it runs
  const uint8_t *host = nullptr;  // its code as memory holds it
  std::vector<uint8_t> copy;     // its code as it was translated
  BlockCode code = nullptr;      // null: no block starts here (the interpreter runs the first instruction)
  uint16_t count = 0;            // instructions, the delay slot included
  uint16_t translated = 0;       // of those, translated; the rest are handed to the interpreter's body
  std::vector<uint8_t> handed;   // 1 for each instruction handed to the interpreter's body, in order
  std::vector<uint16_t> ops;     // the instructions, in order
  uint64_t runs = 0;
};

class Translator {
 public:
  Translator(ExecMemory &memory, const CodeMemory &code) : memory_(memory), code_(code) {}
  // The block at `pc` for the CPU's timing; a Block with no code when none starts there; null when the code memory
  // is full (forget every block, reset it and ask again).
  static constexpr int kMaxInstructions = 64;
  // `limit` instructions at most (a delayed branch's slot may make it one more); ibara-recomp-check shortens a block
  // that differs from the interpreter to find the first instruction that does.
  std::unique_ptr<Block> translate(Sh3 &cpu, uint32_t pc, int limit = kMaxInstructions);

 private:
  ExecMemory &memory_;
  const CodeMemory &code_;
};

}  // namespace ibara::recomp
