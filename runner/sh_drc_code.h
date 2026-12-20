// license:BSD-3-Clause
// copyright-holders:Aaron Giles, David Haywood, R. Belmont
// The code MAME 0.289's SH-3 recompiler holds, for its timing only (Sh3's cache timing). Adapted from MAME's
// src/devices/cpu/drcfe.ipp (do_describe_code, build_sequence: which instructions a block holds and where its
// sequences end), src/devices/cpu/sh/sh_fe.cpp and sh4fe.cpp (which instructions branch or end a sequence) and
// src/devices/cpu/sh/sh.cpp (code_compile_block: the hash table of sequence heads, sequences left to another block,
// and the check that the code at a sequence head is still what was compiled).
//
// The generated code takes the cycles it has gathered off icount at each sequence end, so where sequences end decides
// how many cycles a conditional branch not taken loses (Sh3::run_until_cache). The machine code itself is not
// modelled, so neither is the one thing that depends on its size: MAME flushes the whole cache when its 32 MB fill
// (docs/notes/findings.md).
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ibara {

class Sh3Bus;
class StateWriter;
class StateReader;

class ShDrcCode {
 public:
  // sh_common_execution's COMPILE_BACKWARDS_BYTES, COMPILE_FORWARDS_BYTES and COMPILE_MAX_SEQUENCE.
  static constexpr uint32_t kWindowBack = 64, kWindowForward = 256, kMaxSequence = 64;

  enum : uint8_t {
    kHead = 1,         // the first instruction of a sequence this block compiled (it is in the hash table)
    kEndSequence = 2,  // the last of its sequence: generate_update_cycles, then on to the next PC
    kRedirect = 4,     // the first of a sequence another block already had: a jump there instead of code
    kValidate = 8,     // a head in writable memory: the generated code checks its opcode first
    kLast = 16,        // the last instruction of its block
  };
  struct Desc {
    uint32_t pc = 0;
    uint16_t opcode = 0;
    uint8_t flags = 0;
    uint8_t pad = 0;
  };

  void reset();
  // The hash table: the generated code for `pc`, a sequence head, if any.
  bool find(uint32_t pc, uint32_t &at) const;
  // code_compile_block(0, pc): describe the code around `pc` as the front end does, then enter every sequence head
  // not yet in the hash table (all of them when `pc` already is: the code there changed).
  void compile(uint32_t pc, Sh3Bus &bus);
  const Desc &desc(uint32_t at) const { return descs_[at]; }
  // The instruction compiled after `at` in its block, if any.
  bool next(uint32_t at, uint32_t &following) const;
  // generate_checksum_block with SH2DRC_FASTEST_OPTIONS: the head's opcode is still in memory.
  bool valid(uint32_t at, Sh3Bus &bus) const;

  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  std::vector<Desc> descs_;                     // every block's instructions, block after block
  std::unordered_map<uint32_t, uint32_t> hash_;  // sequence head PC -> its index in descs_
};

}  // namespace ibara
