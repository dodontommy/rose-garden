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
#include <vector>

#include "sh3_bus.h"

namespace ibara {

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
  bool find(uint32_t pc, uint32_t &at) const { return hash_.find(pc, at); }
  // code_compile_block(0, pc): describe the code around `pc` as the front end does, then enter every sequence head
  // not yet in the hash table (all of them when `pc` already is: the code there changed).
  void compile(uint32_t pc, Sh3Bus &bus);
  const Desc &desc(uint32_t at) const { return descs_[at]; }
  size_t size() const { return descs_.size(); }
  // The instruction compiled after `at` in its block, if any.
  bool next(uint32_t at, uint32_t &following) const;
  // generate_checksum_block with SH2DRC_FASTEST_OPTIONS: the head's opcode is still in memory.
  bool valid(uint32_t at, Sh3Bus &bus) const {
    const Desc &d = descs_[at];
    return !(d.flags & kValidate) || fetch(bus, d.pc) == d.opcode;
  }
  // sh4_frontend::read_word: the opcode at the physical address.
  static uint16_t fetch(Sh3Bus &bus, uint32_t pc) {
    const uint32_t pa = pc >= 0xe0000000 ? pc : pc & 0x1fffffff;
    uint32_t v;
    if (direct_read<2>(bus.direct, pa, v)) return static_cast<uint16_t>(v);
    return bus.read16(pa);
  }

  void save(StateWriter &w) const;
  void load(StateReader &r);
  // How many times it has changed (compiled, reset, loaded or put back). Not state.
  uint64_t changes() const { return changes_; }

  // Machine's quick state: from mark() on, the changes are kept so back() can undo them. Compiling only adds entries
  // after the mark's size and changes the hash table, so going back cuts the entries off and undoes the hash table's
  // changes; after a reset or a load the model as it was then is kept whole. back() returns false in that case (the
  // entries before the mark's size were not kept as they were: an engine forgets what it made from them), true when
  // it only cut. unmark() stops keeping. None of this is state.
  void mark();
  bool back();
  void unmark();

 private:
  // A map from a PC to an index in descs_, open-addressed (the recompiler's hash table is looked up at every jump).
  class PcMap {
   public:
    void clear() {
      slots_.clear();
      count_ = 0;
    }
    bool find(uint32_t pc, uint32_t &at) const {
      if (slots_.empty()) return false;
      const size_t mask = slots_.size() - 1;
      for (size_t i = hash(pc) & mask;; i = (i + 1) & mask) {
        const Slot &s = slots_[i];
        if (s.at_plus_one == 0) return false;
        if (s.pc == pc) {
          at = s.at_plus_one - 1;
          return true;
        }
      }
    }
    bool contains(uint32_t pc) const {
      uint32_t at = 0;
      return find(pc, at);
    }
    void set(uint32_t pc, uint32_t at);
    void erase(uint32_t pc);
    size_t size() const { return count_; }
    template <class F>
    void for_each(F f) const {
      for (const Slot &s : slots_)
        if (s.at_plus_one != 0) f(s.pc, s.at_plus_one - 1);
    }

   private:
    struct Slot {
      uint32_t pc = 0, at_plus_one = 0;  // 0: empty
    };
    static size_t hash(uint32_t pc) { return static_cast<size_t>((pc >> 1) * 0x9E3779B1u) >> 8; }
    std::vector<Slot> slots_;
    size_t count_ = 0;
  };

  void stash();

  std::vector<Desc> descs_;  // every block's instructions, block after block
  PcMap hash_;               // sequence head PC -> its index in descs_
  uint64_t changes_ = 0;
  // mark() and back().
  struct Undo {
    uint32_t pc = 0, at_plus_one = 0;  // the hash table's entry for pc before a compile set it (0: none)
  };
  bool marked_ = false;
  uint32_t mark_size_ = 0;
  std::vector<Undo> undo_;
  bool stashed_ = false;  // reset or loaded since the mark: the model as it was then
  size_t stash_undo_ = 0;
  std::vector<Desc> stash_descs_;
  PcMap stash_hash_;
};

}  // namespace ibara
