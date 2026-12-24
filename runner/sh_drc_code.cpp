// license:BSD-3-Clause
// copyright-holders:Aaron Giles, David Haywood, R. Belmont
// Adapted from MAME 0.289 src/devices/cpu/drcfe.ipp, src/devices/cpu/sh/sh_fe.cpp, sh4fe.cpp and sh.cpp (see
// sh_drc_code.h).
#include "sh_drc_code.h"

#include <algorithm>

#include "sh3.h"
#include "state.h"

namespace ibara {
namespace {

constexpr uint32_t SH34_AM = 0x1fffffff;

// What the front end's describe says about an opcode that decides the block's shape: whether it branches (and to
// where, when the target is known), and whether it ends its sequence. sh4_frontend::describe_group_0 and _4 take
// the SH-3/4 opcodes by their low byte first; the rest fall through to sh_common_execution::frontend's.
struct FrontEnd {
  bool branch = false;
  bool end = false;
  bool target_known = false;
  uint32_t target = 0;
};

FrontEnd describe(uint16_t op, uint32_t pc) {
  FrontEnd f;
  const uint32_t lo8 = op & 0xff, lo6 = op & 0x3f, mid = (op >> 8) & 0x0f;
  switch (op >> 12) {
    case 0:
      // BSRF (0x03), BRAF (0x23): the low bytes 0x43/0x83/0xc3 and 0x63/0xa3/0xe3 are SH-3/4 opcodes. RTS (0x0b) and
      // RTE (0x2b) in any of their four low bytes.
      if (lo8 == 0x03 || lo8 == 0x23 || lo6 == 0x0b || lo6 == 0x2b) f.branch = f.end = true;
      break;
    case 4:
      if (lo6 == 0x0b || lo6 == 0x2b)
        f.branch = f.end = true;  // JSR, JMP
      else if (lo8 == 0x07 || lo8 == 0x0e)
        f.end = true;  // LDC.L @Rm+,SR; LDC Rm,SR
      break;
    case 8:
      if (mid == 9 || mid == 11 || mid == 13 || mid == 15) {  // BT, BF, BT/S, BF/S
        f.branch = true;
        f.target_known = true;
        f.target = pc + 2 + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op & 0xff)) * 2) + 2;
      }
      break;
    case 10:
    case 11: {  // BRA, BSR
      f.branch = f.end = true;
      f.target_known = true;
      const int32_t disp = static_cast<int32_t>(static_cast<uint32_t>(op & 0xfff) << 20) >> 20;
      f.target = pc + 2 + static_cast<uint32_t>(disp * 2) + 2;
      break;
    }
    case 12:
      if (mid == 3) f.branch = f.end = true;  // TRAPA
      break;
    default: break;
  }
  return f;
}

}  // namespace

void ShDrcCode::PcMap::set(uint32_t pc, uint32_t at) {
  if ((count_ + 1) * 2 > slots_.size()) {
    // Grow to keep the table at most half full: every entry again into one twice the size.
    std::vector<Slot> old = std::move(slots_);
    slots_.assign(old.empty() ? 1024 : old.size() * 2, Slot{});
    count_ = 0;
    for (const Slot &o : old)
      if (o.at_plus_one != 0) set(o.pc, o.at_plus_one - 1);
  }
  const size_t mask = slots_.size() - 1;
  for (size_t i = hash(pc) & mask;; i = (i + 1) & mask) {
    Slot &s = slots_[i];
    if (s.at_plus_one == 0) {
      s = {pc, at + 1};
      ++count_;
      return;
    }
    if (s.pc == pc) {
      s.at_plus_one = at + 1;
      return;
    }
  }
}

// Linear probing's deletion: the entries after it in its run move back where a lookup would no longer reach them.
void ShDrcCode::PcMap::erase(uint32_t pc) {
  if (slots_.empty()) return;
  const size_t mask = slots_.size() - 1;
  size_t i = hash(pc) & mask;
  for (;; i = (i + 1) & mask) {
    if (slots_[i].at_plus_one == 0) return;
    if (slots_[i].pc == pc) break;
  }
  for (size_t j = (i + 1) & mask; slots_[j].at_plus_one != 0; j = (j + 1) & mask) {
    const size_t home = hash(slots_[j].pc) & mask;
    // It stays when its home lies after the hole, up to where it is (cyclically).
    const bool stays = i <= j ? (i < home && home <= j) : (i < home || home <= j);
    if (stays) continue;
    slots_[i] = slots_[j];
    i = j;
  }
  slots_[i] = Slot{};
  --count_;
}

void ShDrcCode::stash() {
  if (!marked_ || stashed_) return;
  stash_descs_ = descs_;
  stash_hash_ = hash_;
  stash_undo_ = undo_.size();
  stashed_ = true;
}

void ShDrcCode::reset() {
  stash();
  ++changes_;
  descs_.clear();
  hash_.clear();
}

void ShDrcCode::mark() {
  marked_ = true;
  mark_size_ = static_cast<uint32_t>(descs_.size());
  undo_.clear();
  stashed_ = false;
  stash_descs_.clear();
  stash_hash_.clear();
}

void ShDrcCode::unmark() {
  mark();
  marked_ = false;
}

bool ShDrcCode::back() {
  const bool cut = !stashed_;
  if (stashed_) {
    descs_ = std::move(stash_descs_);
    hash_ = std::move(stash_hash_);
    undo_.resize(stash_undo_);
  }
  for (auto it = undo_.rbegin(); it != undo_.rend(); ++it) {
    if (it->at_plus_one)
      hash_.set(it->pc, it->at_plus_one - 1);
    else
      hash_.erase(it->pc);
  }
  descs_.resize(mark_size_);
  ++changes_;
  mark();
  return cut;
}

bool ShDrcCode::next(uint32_t at, uint32_t &following) const {
  if (descs_[at].flags & kLast) return false;
  following = at + 1;
  return true;
}

void ShDrcCode::compile(uint32_t startpc, Sh3Bus &bus) {
  ++changes_;
  // drc_frontend_base::do_describe_code: walk the code from startpc and from every branch target inside the window,
  // each walk ending at a sequence end, the window's edge or code already described.
  struct Slot {
    bool present = false;
    bool branch_target = false;
    bool end = false;
    uint16_t opcode = 0;
  };
  constexpr uint32_t kMaxStackDepth = 100;
  const uint32_t minpc = startpc - std::min(kWindowBack, startpc);
  const uint32_t maxpc = startpc + std::min(kWindowForward, 0xffffffff - startpc);
  std::vector<Slot> slots(kWindowForward + kWindowBack + 2);
  uint32_t stack[kMaxStackDepth];
  uint32_t depth = 0;
  stack[depth++] = startpc;
  while (depth != 0) {
    const uint32_t target = stack[--depth];
    if (slots[target - minpc].present) {
      slots[target - minpc].branch_target = true;
      continue;
    }
    for (uint32_t pc = target; pc >= minpc && pc < maxpc && !slots[pc - minpc].present; pc += 2) {
      Slot &s = slots[pc - minpc];
      s.present = true;
      s.opcode = fetch(bus, pc);
      // first instruction in a sequence is always a branch target
      if (pc == target) s.branch_target = true;
      const FrontEnd f = describe(s.opcode, pc);
      s.end = f.end;
      // if we are a branch within the block range, add the branch target to our stack
      if (f.branch && f.target_known && f.target >= minpc && f.target < maxpc && depth < kMaxStackDepth)
        stack[depth++] = f.target;
      if (f.end) break;
    }
  }

  // drc_frontend_base::build_sequence: startpc to maxpc, then minpc to startpc. A sequence also ends before a branch
  // target, before a gap, and after kMaxSequence instructions in a row.
  const uint32_t first = static_cast<uint32_t>(descs_.size());
  auto build = [&](uint32_t from, uint32_t to) {
    uint32_t consecutive = 0;
    for (uint32_t pc = from; pc < to; pc += 2) {
      const Slot &s = slots[pc - minpc];
      if (!s.present) continue;
      const uint32_t nextpc = pc + 2;
      const bool next_present = nextpc < to && slots[nextpc - minpc].present;
      bool end = s.end;
      if (!next_present)
        end = true;
      else if (slots[nextpc - minpc].branch_target)
        end = true;
      if (++consecutive >= kMaxSequence) end = true;
      if (end) consecutive = 0;
      Desc d;
      d.pc = pc;
      d.opcode = s.opcode;
      d.flags = end ? kEndSequence : 0;
      descs_.push_back(d);
    }
  };
  build(startpc, maxpc);
  build(minpc, startpc);
  descs_.back().flags |= kLast;

  // code_compile_block: each sequence head enters the hash table unless another block has it already (then this
  // block jumps there instead); when the first is already there the code changed, and this block takes over all.
  bool override = false;
  bool head = true;
  for (uint32_t i = first; i < descs_.size(); ++i) {
    Desc &d = descs_[i];
    if (head) {
      const bool exists = hash_.contains(d.pc);
      if (override || !exists || i == first) {
        if (exists && i == first) override = true;
        if (marked_ && !stashed_) {
          uint32_t was = 0;
          undo_.push_back({d.pc, hash_.find(d.pc, was) ? was + 1 : 0});
        }
        hash_.set(d.pc, i);
        d.flags |= kHead;
        // validate this code block if we're not pointing into ROM
        if (bus.writable(d.pc >= 0xe0000000 ? d.pc : d.pc & SH34_AM)) d.flags |= kValidate;
      } else {
        d.flags |= kRedirect;
      }
    }
    head = (d.flags & kEndSequence) != 0;
  }
}

namespace {
struct HashEntry {
  uint32_t pc, at;
};
}  // namespace

void ShDrcCode::save(StateWriter &w) const {
  w.vec(descs_);
  std::vector<HashEntry> hash;
  hash.reserve(hash_.size());
  hash_.for_each([&hash](uint32_t pc, uint32_t at) { hash.push_back({pc, at}); });
  std::sort(hash.begin(), hash.end(), [](const HashEntry &a, const HashEntry &b) { return a.pc < b.pc; });
  w.vec(hash);
}

void ShDrcCode::load(StateReader &r) {
  stash();
  ++changes_;
  r.vec(descs_);
  std::vector<HashEntry> hash;
  r.vec(hash);
  hash_.clear();
  for (const HashEntry &e : hash) {
    if (e.at >= descs_.size()) throw StateError("the state does not fit this machine");
    hash_.set(e.pc, e.at);
  }
  if (!descs_.empty() && !(descs_.back().flags & kLast)) throw StateError("the state does not fit this machine");
}

}  // namespace ibara
