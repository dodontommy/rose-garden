// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// Repeated from runner/sh3.cpp's Sh3::run_until and Sh3::run_until_cache (adapted from MAME 0.289's sh4.cpp
// execute_run and execute_run_drc with sh7709s.cpp's code generation; see stepper.h). Keep them alike line for line.
#include "stepper.h"

#include "drc_ops.h"
#include "sh3_access.h"

namespace ibara::recomp {
namespace {

using A = Sh3Access;
constexpr uint32_t SH_T = 0x00000001;
constexpr uint32_t SH34_AM = 0x1fffffff;
constexpr uint8_t kSlotNone = 0, kSlotUpdate = 1, kSlotRte = 2;

struct Fetching {
  bool *flag;
  explicit Fetching(bool *f) : flag(f) {
    if (flag) *flag = true;
  }
  ~Fetching() {
    if (flag) *flag = false;
  }
};

}  // namespace

uint16_t Stepper::fetch(uint32_t pc) {
  Fetching f(fetching_);
  return A::bus(cpu_).read16(pc & SH34_AM);
}

// Sh3::run_until's loop body.
void Stepper::step() {
  auto &s = A::s(cpu_);
  if (A::observe(cpu_)) A::observe_line(cpu_);
  const uint16_t opcode = fetch(s.pc);
  if (s.delay) {
    s.pc = s.delay;
    s.delay = 0;
  } else {
    s.pc += 2;
  }
  A::execute_one(cpu_, opcode);
  if (A::test_irq(cpu_) && !s.delay) A::check_pending_irq(cpu_);
  A::icount(cpu_)--;
}

// Sh3::drc_jump, with the nocode handler reached through nocode() below.
uint32_t Stepper::jump() {
  uint32_t at = 0;
  bool found = false;
  {
    Fetching f(fetching_);
    found = A::code(cpu_).find(A::s(cpu_).pc, at) && A::code(cpu_).valid(at, A::bus(cpu_));
  }
  if (found) return at;
  return nocode();
}

uint32_t Stepper::nocode() {
  if (before_compile_) before_compile_();
  Fetching f(fetching_);
  return A::drc_nocode(cpu_);
}

void Stepper::complete_validate() {
  bool valid = false;
  {
    Fetching f(fetching_);
    valid = A::code(cpu_).valid(at_, A::bus(cpu_));
  }
  if (!valid) at_ = nocode();
}

bool Stepper::try_jump(uint32_t pc, uint32_t &at) {
  Fetching f(fetching_);
  return A::code(cpu_).find(pc, at) && A::code(cpu_).valid(at, A::bus(cpu_));
}

bool Stepper::valid_at(uint32_t at) {
  Fetching f(fetching_);
  return A::code(cpu_).valid(at, A::bus(cpu_));
}

// run_until_cache before its loop.
void Stepper::begin_cache() {
  auto &s = A::s(cpu_);
  if (s.delay) {
    if (A::observe(cpu_)) A::observe_line(cpu_);
    const uint16_t opcode = fetch(s.pc);
    s.pc = s.delay;
    s.delay = 0;
    A::slot_update(cpu_) = kSlotNone;
    A::execute_one(cpu_, opcode);
    A::icount(cpu_)--;
  }
  A::drc_pc(cpu_) = s.pc;
  A::drc_check_irq(cpu_);
  at_ = jump();
}

// run_until_cache's loop body: `continue` there is `return false` here, `return` is `return true`.
bool Stepper::step_cache() {
  enum { kActNone, kActTake, kActTakeJump, kActCheck, kActDrop, kActLose };
  auto &s = A::s(cpu_);
  ShDrcCode &code = A::code(cpu_);
  int &icount = A::icount(cpu_);
  int &pending = A::pending(cpu_);
  uint32_t &drc_pc = A::drc_pc(cpu_);
  uint8_t &slot_update = A::slot_update(cpu_);
  Sh7709sCache &cache = A::cache(cpu_);

  if (A::observe(cpu_)) A::observe_line(cpu_);
  const uint32_t insn_pc = s.pc;
  const uint16_t opcode = fetch(insn_pc);
  const bool in_slot = s.delay != 0;
  if (!in_slot && code.desc(at_).pc != insn_pc) at_ = jump();
  if (in_slot) {
    s.pc = s.delay;
    s.delay = 0;
  } else {
    s.pc += 2;
  }
  const DrcOp &d = drc_op(opcode);
  for (uint32_t f : A::pc_flushes(cpu_))
    if (f == insn_pc) drc_pc = insn_pc;
  pending += d.cycles;
  const uint32_t group = opcode >> 12;
  if (group == 0 || group == 4 || group == 15) {
    cache.update_icache_tick();
    icount -= static_cast<int>(cache.access_penalty(drc_pc, false));
  }
  if (d.arg0) A::arg0(cpu_) = opcode;
  if (d.illegal) drc_pc = insn_pc;
  const bool t = (s.sr & SH_T) != 0;
  int act = kActNone;
  if (d.kind == kDrcSleep && !in_slot) {
    if (s.sleep_mode == 2) {
      s.sleep_mode = 0;
      act = kActLose;
    } else {
      s.sleep_mode = 1;
      icount -= pending;
      pending = 0;
      if (icount < 0) {
        s.pc = insn_pc;
        drc_pc = insn_pc;
        return true;
      }
    }
  } else {
    A::no_penalty(cpu_) = d.no_penalty;
    A::interpreter_body(cpu_) = d.arg0 && !d.illegal;
    A::execute_one(cpu_, opcode);
    A::no_penalty(cpu_) = false;
    A::interpreter_body(cpu_) = false;
  }

  if (in_slot) {
    if (slot_update == kSlotUpdate) act = kActTakeJump;
    if (slot_update == kSlotRte) act = kActCheck;
    slot_update = kSlotNone;
  } else {
    switch (d.kind) {
      case kDrcAccess: act = kActTake; break;
      case kDrcCond: act = ((((opcode >> 8) & 15) == 9) == t) ? kActTakeJump : kActLose; break;
      case kDrcDelayed: slot_update = kSlotUpdate; break;
      case kDrcCondDelayed:
        if (s.delay)
          slot_update = kSlotUpdate;
        else
          act = kActLose;
        break;
      case kDrcRte: slot_update = kSlotRte; break;
      case kDrcLdcSr:
      case kDrcLdcmSr: act = kActCheck; break;
      case kDrcTrapa: act = kActDrop; break;
      default: break;
    }
  }
  switch (act) {
    case kActTake:
    case kActTakeJump:
      icount -= pending;
      pending = 0;
      if (icount < 0) {
        drc_pc = s.pc;
        return true;
      }
      if (act == kActTakeJump) {
        at_ = jump();
        return false;
      }
      break;
    case kActCheck:
      pending = 0;
      drc_pc = s.pc;
      A::drc_check_irq(cpu_);
      at_ = jump();
      return false;
    case kActLose: pending = 0; break;
    case kActDrop:
      pending = 0;
      drc_pc = s.pc;
      at_ = jump();
      return false;
    default: break;
  }
  if (s.delay) return false;

  if (!(code.desc(at_).flags & ShDrcCode::kEndSequence)) {
    ++at_;
    return false;
  }
  if (pending > 0) {
    icount -= pending;
    pending = 0;
    if (icount < 0) {
      drc_pc = s.pc;
      return true;
    }
  }
  uint32_t following = 0;
  if (code.next(at_, following) && code.desc(following).pc == s.pc &&
      !(code.desc(following).flags & ShDrcCode::kRedirect)) {
    at_ = following;
    complete_validate();
  } else {
    at_ = jump();
  }
  return false;
}

}  // namespace ibara::recomp
