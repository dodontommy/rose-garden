// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// The instructions' meaning, cycle charges and the cache timing's model are runner/sh3.cpp's (adapted from MAME 0.289's
// sh.cpp, sh4.cpp, sh_fe.cpp, sh4fe.cpp and sh7709s.cpp), written here as machine code instead of C++. Each emit_*
// below names the Sh3 body it stands for; README.md says what a block promises and how ibara-recomp-check proves it.
#include "translator.h"

#include <cstddef>
#include <cstring>

#include "drc_ops.h"
#include "exec_memory.h"
#include "sh3_access.h"
#include "sljitLir.h"

#if !(defined SLJIT_64BIT_ARCHITECTURE && SLJIT_64BIT_ARCHITECTURE)
#error "the recompiler needs a 64-bit host (x86-64 or arm64)"
#endif

namespace ibara::recomp {
namespace {

using A = Sh3Access;
constexpr uint32_t SH34_AM = 0x1fffffff;
constexpr uint32_t SH_T = 0x001, SH_S = 0x002, SH_Q = 0x100, SH_M = 0x200;
constexpr uint32_t kRamBase = 0x0C000000, kRamSize = 0x800000;

static_assert(sizeof(ShDrcCode::Desc) == 8 && offsetof(ShDrcCode::Desc, pc) == 0 &&
              offsetof(ShDrcCode::Desc, flags) == 6);

// ---- What generated code calls: the interpreter's own memory accessors and bodies ----

// A write the block made may have changed its own code (or, through a device, any memory): the block leaves before
// its next instruction, so the interpreter fetches what is there now.
void note_write(BlockContext *c, uint32_t a) {
  const Block *b = c->block;
  if (!b->writable) return;
  const uint32_t p = a & SH34_AM;
  if (p - b->phys < b->bytes) {
    c->code_written = 1;
    return;
  }
  if (p - kRamBase >= kRamSize && std::memcmp(b->host, b->copy.data(), b->bytes) != 0) c->code_written = 1;
}

sljit_u32 SLJIT_FUNC h_rd8(BlockContext *c, sljit_u32 a) { return A::read_byte(*c->cpu, a); }
sljit_u32 SLJIT_FUNC h_rd16(BlockContext *c, sljit_u32 a) { return A::read_word(*c->cpu, a); }
sljit_u32 SLJIT_FUNC h_rd32(BlockContext *c, sljit_u32 a) { return A::read_long(*c->cpu, a); }
// MOV.W/MOV.L @(disp,PC): the cache timing's recompiler folds them into constants, so they pay no access penalty.
sljit_u32 SLJIT_FUNC h_rd16_np(BlockContext *c, sljit_u32 a) {
  A::no_penalty(*c->cpu) = true;
  const uint16_t v = A::read_word(*c->cpu, a);
  A::no_penalty(*c->cpu) = false;
  return v;
}
sljit_u32 SLJIT_FUNC h_rd32_np(BlockContext *c, sljit_u32 a) {
  A::no_penalty(*c->cpu) = true;
  const uint32_t v = A::read_long(*c->cpu, a);
  A::no_penalty(*c->cpu) = false;
  return v;
}
void SLJIT_FUNC h_wr8(BlockContext *c, sljit_u32 a, sljit_u32 d) {
  A::write_byte(*c->cpu, a, static_cast<uint8_t>(d));
  note_write(c, a);
}
void SLJIT_FUNC h_wr16(BlockContext *c, sljit_u32 a, sljit_u32 d) {
  A::write_word(*c->cpu, a, static_cast<uint16_t>(d));
  note_write(c, a);
}
void SLJIT_FUNC h_wr32(BlockContext *c, sljit_u32 a, sljit_u32 d) {
  A::write_long(*c->cpu, a, d);
  note_write(c, a);
}
// sh7709s_device::generate_group_0/4/15: cfunc_drc_update_icache before the instruction (Stepper::step_cache).
void SLJIT_FUNC h_icache(BlockContext *c) {
  Sh3 &cpu = *c->cpu;
  A::cache(cpu).update_icache_tick();
  A::icount(cpu) -= static_cast<int>(A::cache(cpu).access_penalty(A::drc_pc(cpu), false));
}
// An instruction handed to the interpreter: its body, with what the cache timing's loop sets around it.
void SLJIT_FUNC h_interp(BlockContext *c, sljit_u32 opcode) {
  Sh3 &cpu = *c->cpu;
  const auto op = static_cast<uint16_t>(opcode);
  if (A::cache_timing(cpu)) {
    const DrcOp &d = drc_op(op);
    if (d.arg0) A::arg0(cpu) = op;
    A::no_penalty(cpu) = d.no_penalty;
    A::interpreter_body(cpu) = d.arg0 && !d.illegal;
    A::execute_one(cpu, op);
    A::no_penalty(cpu) = false;
    A::interpreter_body(cpu) = false;
  } else {
    A::execute_one(cpu, op);
  }
}
// The same for one that may write memory: did the block's own code change?
void SLJIT_FUNC h_interp_w(BlockContext *c, sljit_u32 opcode) {
  h_interp(c, opcode);
  const Block *b = c->block;
  if (b->writable && std::memcmp(b->host, b->copy.data(), b->bytes) != 0) c->code_written = 1;
}

// Whether a handed instruction can write memory (Sh3's bodies): all but those known only to read or touch registers.
bool may_write(uint16_t op) {
  const uint32_t lo8 = op & 0xff, lo4 = op & 15;
  switch (op >> 12) {
    case 0:
      return !(lo4 == 0xf || (lo8 & 0x8f) == 0x82 || lo8 == 0x83 || (lo8 & 0x7f) == 0x38 || (lo8 & 0x7f) == 0x48 ||
               (lo8 & 0x7f) == 0x58 || (lo8 & 0x7f) == 0x5a || (lo8 & 0x7f) == 0x6a);
    case 3: return false;
    case 4: return !(lo4 == 0x6 || lo4 == 0x7 || lo4 == 0xa || lo4 == 0xc || lo4 == 0xd || lo4 == 0xe || lo4 == 0xf);
    default: return true;
  }
}

// ---- Which instructions end a block, and which branch ----

enum Cls : uint8_t { kOp, kTerm, kCond, kDelayed, kCondDelayed };

Cls classify(uint16_t op) {
  if (drc_op(op).illegal) return kTerm;  // ILLEGAL in MAME's recompiler (a NOP to the interpreter)
  const uint32_t lo8 = op & 0xff, lo6 = op & 0x3f;
  switch (op >> 12) {
    case 0:
      if (lo8 == 0x03 || lo8 == 0x23) return kDelayed;  // BSRF, BRAF (other low bytes are SH-3/4 opcodes)
      if (lo6 == 0x0b) return kDelayed;                 // RTS
      if (lo6 == 0x1b || lo6 == 0x2b) return kTerm;     // SLEEP, RTE
      return kOp;
    case 4:
      if (lo6 == 0x0b || lo6 == 0x2b) return kDelayed;  // JSR, JMP
      if (lo8 == 0x07 || lo8 == 0x0e) return kTerm;     // LDC.L @Rm+,SR; LDC Rm,SR
      return kOp;
    case 8:
      switch ((op >> 8) & 15) {
        case 9: case 11: return kCond;
        case 13: case 15: return kCondDelayed;
        default: return kOp;
      }
    case 10: case 11: return kDelayed;
    case 12: return ((op >> 8) & 15) == 3 ? kTerm : kOp;  // TRAPA
    default: return kOp;
  }
}

struct Insn {
  uint32_t pc;
  uint16_t op;
  Cls cls;
};

// ---- The emitter ----

constexpr sljit_s32 CTX = SLJIT_S0, CPU = SLJIT_S1, IC = SLJIT_S2, PEND = SLJIT_S3, AT = SLJIT_S4;
constexpr sljit_s32 R0 = SLJIT_R0, R1 = SLJIT_R1, R2 = SLJIT_R2, R3 = SLJIT_R3;
constexpr uint64_t kPcDynamic = ~uint64_t{0};

// The SH-3 PC as the interpreter holds it while an instruction runs: the instruction's address plus 2, or in a delay
// slot the branch target (a constant, or held in memory for a register branch).
struct Pc {
  bool known;
  uint32_t value;
};

// What the code emitted so far on one path leaves in memory, for the code after it.
struct Path {
  bool irq_maybe = true;       // interpreter timing: test_irq_ may be set (nothing has looked since the last call)
  bool written_maybe = false;  // code_written may be set
  uint64_t pc_mem = 0;         // what s_.pc holds in memory: a constant, or kPcDynamic
};

struct Stub {
  std::vector<sljit_jump *> jumps;
  uint32_t executed = 0;
  Exit exit = kExitNext;
  Pc pc{true, 0};
  int delay = 0;  // 0: s_.delay stays 0; 1: the constant below; 2: already in memory
  uint32_t delay_value = 0;
};

// Operands: a field of the CPU (an offset from the CPU's address), an immediate, a register.
#define M(off) SLJIT_MEM1(SLJIT_S1), static_cast<sljit_sw>(off)
#define IMM(v) SLJIT_IMM, static_cast<sljit_sw>(static_cast<int32_t>(static_cast<uint32_t>(v)))
#define REG(r) (r), 0

class Emitter {
 public:
  Emitter(sljit_compiler *c, Sh3 &cpu, Block &block, const std::vector<Insn> &insns)
      : C(c), cpu_(cpu), block_(block), insns_(insns), cache_(A::cache_timing(cpu)), handed_(insns.size(), 0) {
    auto &s = A::s(cpu);
    o_r_ = A::offset(cpu, &s.r[0]);
    o_pc_ = A::offset(cpu, &s.pc);
    o_pr_ = A::offset(cpu, &s.pr);
    o_sr_ = A::offset(cpu, &s.sr);
    o_gbr_ = A::offset(cpu, &s.gbr);
    o_vbr_ = A::offset(cpu, &s.vbr);
    o_mach_ = A::offset(cpu, &s.mach);
    o_macl_ = A::offset(cpu, &s.macl);
    o_ea_ = A::offset(cpu, &s.ea);
    o_delay_ = A::offset(cpu, &s.delay);
    o_ssr_ = A::offset(cpu, &s.ssr);
    o_spc_ = A::offset(cpu, &s.spc);
    o_sgr_ = A::offset(cpu, &s.sgr);
    o_dbr_ = A::offset(cpu, &s.dbr);
    o_icount_ = A::offset(cpu, &A::icount(cpu));
    o_test_irq_ = A::offset(cpu, &A::test_irq(cpu));
    o_pending_ = A::offset(cpu, &A::pending(cpu));
    o_drc_pc_ = A::offset(cpu, &A::drc_pc(cpu));
    o_arg0_ = A::offset(cpu, &A::arg0(cpu));
    flushes_ = A::pc_flushes(cpu);
  }

  bool emit() {
    if (sljit_emit_enter(C, 0, SLJIT_ARGS1V(P), 4, 5, 0) != SLJIT_SUCCESS) return false;
    sljit_emit_op1(C, SLJIT_MOV_P, CPU, 0, SLJIT_MEM1(CTX), offsetof(BlockContext, cpu));
    sljit_emit_op1(C, SLJIT_MOV32, IC, 0, M(o_icount_));
    if (cache_) {
      sljit_emit_op1(C, SLJIT_MOV32, PEND, 0, M(o_pending_));
      sljit_emit_op1(C, SLJIT_MOV32, AT, 0, SLJIT_MEM1(CTX), offsetof(BlockContext, at));
    }
    Path p;
    p.pc_mem = insns_[0].pc;
    run_from(0, p);
    for (Stub &s : stubs_) {
      sljit_label *l = sljit_emit_label(C);
      for (sljit_jump *j : s.jumps) sljit_set_label(j, l);
      emit_exit(s);
    }
    return sljit_get_compiler_error(C) == SLJIT_SUCCESS;
  }

  const std::vector<uint8_t> &handed() const { return handed_; }

 private:
  sljit_sw r(uint32_t n) const { return o_r_ + static_cast<sljit_sw>(4 * n); }
  void ld(sljit_s32 reg, sljit_sw off) { sljit_emit_op1(C, SLJIT_MOV32, REG(reg), M(off)); }
  void st(sljit_sw off, sljit_s32 reg) { sljit_emit_op1(C, SLJIT_MOV32, M(off), REG(reg)); }
  void sti(sljit_sw off, uint32_t v) { sljit_emit_op1(C, SLJIT_MOV32, M(off), IMM(v)); }
  void op2(sljit_s32 op, sljit_s32 d, sljit_s32 a, sljit_s32 b) { sljit_emit_op2(C, op, REG(d), REG(a), REG(b)); }
  void op2i(sljit_s32 op, sljit_s32 d, sljit_s32 a, uint32_t v) { sljit_emit_op2(C, op, REG(d), REG(a), IMM(v)); }

  // T from the flags of the operation just emitted: `pre` loads R2 = SR & ~T before that operation.
  void t_pre() {
    ld(R2, o_sr_);
    op2i(SLJIT_AND32, R2, R2, ~SH_T);
  }
  void t_post(sljit_s32 cond) {
    sljit_emit_op_flags(C, SLJIT_OR32, REG(R2), cond);
    st(o_sr_, R2);
  }
  // T = (a <cond> b), 32-bit.
  void t_cmp(sljit_s32 cond, sljit_s32 a, sljit_sw aw, sljit_s32 b, sljit_sw bw) {
    t_pre();
    const sljit_s32 set = (cond == SLJIT_EQUAL || cond == SLJIT_NOT_EQUAL) ? SLJIT_SET_Z : SLJIT_SET(cond & ~1);
    sljit_emit_op2u(C, SLJIT_SUB32 | set, a, aw, b, bw);
    t_post(cond);
  }
  // T = bit 0 of `reg` (which holds 0 or 1 in its low bit; the rest is masked off).
  void t_from_bit(sljit_s32 reg) {
    op2i(SLJIT_AND32, reg, reg, 1);
    ld(R2, o_sr_);
    op2i(SLJIT_AND32, R2, R2, ~SH_T);
    op2(SLJIT_OR32, R2, R2, reg);
    st(o_sr_, R2);
  }
  // The T bit, 0 or 1, into `reg`.
  void load_t(sljit_s32 reg) {
    ld(reg, o_sr_);
    op2i(SLJIT_AND32, reg, reg, SH_T);
  }

  // The interpreter's PC during the instruction into `reg`.
  void load_pc(sljit_s32 reg, const Pc &pc) {
    if (pc.known)
      sljit_emit_op1(C, SLJIT_MOV32, REG(reg), IMM(pc.value));
    else
      ld(reg, o_pc_);
  }
  void store_pc(const Pc &pc, Path &p) {
    if (!pc.known) return;  // a register branch's delay slot: s_.pc in memory already holds the target
    if (p.pc_mem == pc.value) return;
    sti(o_pc_, pc.value);
    p.pc_mem = pc.value;
  }

  // A call to one of the functions above, which may look at anything: icount and the PC are stored first, icount
  // reloaded after. R1 and R2 hold the arguments after the context.
  void call(void *fn, sljit_s32 types, const Pc &pc, Path &p, bool may_write) {
    store_pc(pc, p);
    st(o_icount_, IC);
    sljit_emit_op1(C, SLJIT_MOV_P, REG(R0), REG(CTX));
    sljit_emit_icall(C, SLJIT_CALL, types, SLJIT_IMM, SLJIT_FUNC_ADDR(fn));
    ld(IC, o_icount_);
    p.irq_maybe = true;
    if (may_write && block_.writable) p.written_maybe = true;
  }
  // Reads: address in R1, value in R0 (sign-extended for bytes and words).
  void read(int size, const Pc &pc, Path &p, bool no_penalty = false) {
    void *fn = size == 1 ? reinterpret_cast<void *>(h_rd8)
               : size == 2 ? (no_penalty ? reinterpret_cast<void *>(h_rd16_np) : reinterpret_cast<void *>(h_rd16))
                           : (no_penalty ? reinterpret_cast<void *>(h_rd32_np) : reinterpret_cast<void *>(h_rd32));
    call(fn, SLJIT_ARGS2(32, P, 32), pc, p, false);
    if (size == 1) sljit_emit_op1(C, SLJIT_MOV32_S8, REG(R0), REG(R0));
    if (size == 2) sljit_emit_op1(C, SLJIT_MOV32_S16, REG(R0), REG(R0));
  }
  // Writes: address in R1, data in R2.
  void write(int size, const Pc &pc, Path &p) {
    void *fn = size == 1 ? reinterpret_cast<void *>(h_wr8)
               : size == 2 ? reinterpret_cast<void *>(h_wr16)
                           : reinterpret_cast<void *>(h_wr32);
    call(fn, SLJIT_ARGS3V(P, 32, 32), pc, p, true);
  }
  void interp(uint16_t op, const Pc &pc, Path &p) {
    sljit_emit_op1(C, SLJIT_MOV32, REG(R1), IMM(op));
    const bool w = may_write(op);
    call(w ? reinterpret_cast<void *>(h_interp_w) : reinterpret_cast<void *>(h_interp), SLJIT_ARGS2V(P, 32), pc, p, w);
  }

  // ---- exits ----

  Stub &stub(uint32_t executed, Exit exit, Pc pc) {
    stubs_.push_back(Stub{});
    Stub &s = stubs_.back();
    s.executed = executed;
    s.exit = exit;
    s.pc = pc;
    return s;
  }
  void emit_exit(const Stub &s) {
    st(o_icount_, IC);
    if (cache_) {
      st(o_pending_, PEND);
      sljit_emit_op1(C, SLJIT_MOV32, SLJIT_MEM1(CTX), offsetof(BlockContext, at), REG(AT));
    }
    if (s.pc.known) sti(o_pc_, s.pc.value);
    if (s.delay == 1) sti(o_delay_, s.delay_value);
    if (s.exit == kExitSlice) {
      // run_until_cache: drc_pc_ = s_.pc, then return.
      if (s.pc.known) {
        sti(o_drc_pc_, s.pc.value);
      } else {
        ld(R0, o_pc_);
        st(o_drc_pc_, R0);
      }
    }
    sljit_emit_op1(C, SLJIT_MOV32, SLJIT_MEM1(CTX), offsetof(BlockContext, executed), IMM(s.executed));
    sljit_emit_op1(C, SLJIT_MOV32, SLJIT_MEM1(CTX), offsetof(BlockContext, exit), IMM(s.exit));
    sljit_emit_return_void(C);
  }
  void exit_now(uint32_t executed, Exit exit, Pc pc) {
    Stub s;
    s.executed = executed;
    s.exit = exit;
    s.pc = pc;
    emit_exit(s);
  }

  // ---- the walk over the block ----

  void run_from(size_t i, Path p) {
    for (; i < insns_.size(); ++i) {
      const Insn &in = insns_[i];
      const Pc here{true, in.pc};
      if (cache_ && i == 0) {
        // run_until_cache: the generated code must be at this instruction, or it jumps through the hash table first;
        // the interpreter's loop does that.
        desc_address(R1);
        sljit_emit_op1(C, SLJIT_MOV32, REG(R0), SLJIT_MEM1(R1), 0);
        stub(0, kExitNext, here).jumps.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(in.pc)));
      }
      check_written(i, here, p);
      const Pc next{true, in.pc + 2};
      switch (in.cls) {
        case kOp: {
          one(in, Pc{true, in.pc + 2}, p);
          if (!cache_) {
            irq_check(i + 1, next, p);
            if (i + 1 < insns_.size())
              stub(static_cast<uint32_t>(i + 1), kExitNext, next)
                  .jumps.push_back(sljit_emit_cmp(C, SLJIT_SIG_LESS_EQUAL | SLJIT_32, REG(IC), IMM(0)));
          } else {
            act_access(in.op, static_cast<uint32_t>(i + 1), next);
            sequence(static_cast<uint32_t>(i + 1), next);
          }
          break;
        }
        case kCond: emit_cond(i, p); return;
        case kDelayed: emit_delayed(i, p); return;
        case kCondDelayed: emit_cond_delayed(i, p); return;
        default: return;
      }
    }
    exit_now(static_cast<uint32_t>(insns_.size()), kExitNext, Pc{true, insns_.back().pc + 2});
  }

  // A write before this instruction may have changed the block's code: leave, so the interpreter fetches it.
  void check_written(size_t i, const Pc &here, Path &p) {
    if (i == 0 || !p.written_maybe) return;
    stub(static_cast<uint32_t>(i), kExitNext, here)
        .jumps.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, SLJIT_MEM1(CTX),
                                        offsetof(BlockContext, code_written), IMM(0)));
  }

  // Interpreter timing, after an instruction outside a delay slot: run_until takes a pending interrupt here. The
  // block leaves; the engine takes it (Engine, "after a block").
  void irq_check(size_t executed, const Pc &next, Path &p) {
    if (!p.irq_maybe) return;
    sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R0), M(o_test_irq_));
    stub(static_cast<uint32_t>(executed), kExitNext, next)
        .jumps.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(0)));
    p.irq_maybe = false;
  }

  // Cache timing: R1 = &descs[at].
  void desc_address(sljit_s32 reg) {
    sljit_emit_op1(C, SLJIT_MOV_P, REG(reg), SLJIT_MEM1(CTX), offsetof(BlockContext, descs));
    sljit_emit_op1(C, SLJIT_MOV_U32, REG(R3), REG(AT));
    sljit_emit_op2(C, SLJIT_SHL, REG(R3), REG(R3), SLJIT_IMM, 3);
    sljit_emit_op2(C, SLJIT_ADD, REG(reg), REG(reg), REG(R3));
  }

  // Cache timing, generate_update_cycles: the gathered cycles off icount; the slice ends if it went below zero.
  void take(uint32_t executed, const Pc &next) {
    op2(SLJIT_SUB32, IC, IC, PEND);
    sljit_emit_op1(C, SLJIT_MOV32, REG(PEND), IMM(0));
    stub(executed, kExitSlice, next).jumps.push_back(sljit_emit_cmp(C, SLJIT_SIG_LESS | SLJIT_32, REG(IC), IMM(0)));
  }
  void act_access(uint16_t op, uint32_t executed, const Pc &next) {
    if (drc_op(op).kind == kDrcAccess) take(executed, next);
  }

  // Cache timing, the end of a pass outside a delay slot: the next instruction of the sequence, or the sequence's end
  // (its cycles taken off, then the next sequence of the code model's block if it starts here, else the hash table).
  void sequence(uint32_t executed, const Pc &next) {
    desc_address(R1);
    sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R2), SLJIT_MEM1(R1), 6);
    sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R2), IMM(ShDrcCode::kEndSequence));
    sljit_jump *not_end = sljit_emit_jump(C, SLJIT_ZERO);
    sljit_jump *nothing = sljit_emit_cmp(C, SLJIT_SIG_LESS_EQUAL | SLJIT_32, REG(PEND), IMM(0));
    take(executed, next);
    sljit_set_label(nothing, sljit_emit_label(C));
    sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R2), IMM(ShDrcCode::kLast));
    stub(executed, kExitJump, next).jumps.push_back(sljit_emit_jump(C, SLJIT_NOT_ZERO));
    stub(executed, kExitJump, next)
        .jumps.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, SLJIT_MEM1(R1), 8, IMM(next.value)));
    sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R2), SLJIT_MEM1(R1), 8 + 6);
    sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R2), IMM(ShDrcCode::kRedirect));
    stub(executed, kExitJump, next).jumps.push_back(sljit_emit_jump(C, SLJIT_NOT_ZERO));
    op2i(SLJIT_ADD32, AT, AT, 1);
    sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R2), IMM(ShDrcCode::kValidate));
    stub(executed, kExitValidate, next).jumps.push_back(sljit_emit_jump(C, SLJIT_NOT_ZERO));
    sljit_jump *join = sljit_emit_jump(C, SLJIT_JUMP);
    sljit_set_label(not_end, sljit_emit_label(C));
    op2i(SLJIT_ADD32, AT, AT, 1);
    sljit_set_label(join, sljit_emit_label(C));
  }

  // The cache timing's work before an instruction's body (Stepper::step_cache), then the body.
  void prelude(const Insn &in, const Pc &pc, Path &p) {
    if (!cache_) return;
    for (uint32_t f : flushes_)
      if (f == in.pc) {
        sti(o_drc_pc_, in.pc);
        break;
      }
    op2i(SLJIT_ADD32, PEND, PEND, drc_op(in.op).cycles);
    const uint32_t group = in.op >> 12u;
    if (group == 0 || group == 4 || group == 15) call(reinterpret_cast<void *>(h_icache), SLJIT_ARGS1V(P), pc, p, false);
  }

  // Cache timing: instructions MAME's recompiler calls as C functions whose bodies touch only registers and charge no
  // extra cycles (DIV1, SUBV, ADDV, SHAD, SHLD): the loop's only trace around them is arg0_, so they are translated.
  static bool plain_cfunc(uint16_t op) {
    const uint32_t lo4 = op & 15;
    if (op >> 12 == 3) return lo4 == 4 || lo4 == 11 || lo4 == 15;
    if (op >> 12 == 4) return lo4 == 0xc || lo4 == 0xd;
    return false;
  }

  // One instruction that does not branch: the prelude, its body (translated or handed over), its cycles in the
  // interpreter timing.
  void one(const Insn &in, const Pc &pc, Path &p) {
    prelude(in, pc, p);
    int extra = 0;
    bool cfunc = cache_ && drc_op(in.op).arg0;
    if (cfunc && plain_cfunc(in.op)) {
      sti(o_arg0_, in.op);  // what the cache timing's loop stores before such a body
      cfunc = false;
    }
    if (cfunc || !body(in.op, pc, p, extra)) {
      interp(in.op, pc, p);
      extra = 0;  // the body took its own extra cycles off icount
      handed_[static_cast<size_t>(&in - insns_.data())] = 1;
    }
    if (!cache_) op2i(SLJIT_SUB32, IC, IC, static_cast<uint32_t>(1 + extra));
  }

  // BT, BF.
  void emit_cond(size_t i, Path &p) {
    const Insn &in = insns_[i];
    const bool bt = ((in.op >> 8) & 15) == 9;
    const uint32_t target = in.pc + 4 + static_cast<uint32_t>(static_cast<int8_t>(in.op & 0xff)) * 2;
    const Pc pc{true, in.pc + 2};
    prelude(in, pc, p);
    load_t(R0);
    sljit_jump *not_taken = sljit_emit_cmp(C, (bt ? SLJIT_EQUAL : SLJIT_NOT_EQUAL) | SLJIT_32, REG(R0), IMM(0));
    const auto executed = static_cast<uint32_t>(i + 1);
    // taken: s_.pc = s_.ea = target
    sti(o_ea_, target);
    if (!cache_) {
      op2i(SLJIT_SUB32, IC, IC, 3);
      exit_now(executed, kExitNext, Pc{true, target});
    } else {
      take(executed, Pc{true, target});
      exit_now(executed, kExitJump, Pc{true, target});
    }
    sljit_set_label(not_taken, sljit_emit_label(C));
    if (!cache_) {
      op2i(SLJIT_SUB32, IC, IC, 1);
    } else {
      sljit_emit_op1(C, SLJIT_MOV32, REG(PEND), IMM(0));  // the path not taken loses the gathered cycles
      sequence(executed, Pc{true, in.pc + 2});
    }
    exit_now(executed, kExitNext, Pc{true, in.pc + 2});
  }

  // BRA, BSR, BRAF, BSRF, JMP, JSR, RTS: the branch, then its delay slot, then the block ends.
  void emit_delayed(size_t i, Path &p) {
    const Insn &in = insns_[i];
    const Pc pc{true, in.pc + 2};
    prelude(in, pc, p);
    const uint32_t lo6 = in.op & 0x3f, n = (in.op >> 8) & 15;
    const uint32_t group = in.op >> 12u;
    int extra = 1;
    Pc target{false, 0};
    if (group == 10 || group == 11) {
      // BRA, BSR: s_.delay = s_.ea = s_.pc + sext12(d) * 2 + 2
      const int32_t disp = static_cast<int32_t>(static_cast<uint32_t>(in.op & 0xfff) << 20) >> 20;
      target = Pc{true, in.pc + 4 + static_cast<uint32_t>(disp * 2)};
      if (group == 11) sti(o_pr_, in.pc + 4);
      sti(o_ea_, target.value);
    } else if (group == 0 && (in.op & 0xff) == 0x23) {  // BRAF: s_.delay = s_.pc + s_.r[m] + 2
      ld(R0, r(n));
      op2i(SLJIT_ADD32, R0, R0, in.pc + 4);
      st(o_delay_, R0);
    } else if (group == 0 && (in.op & 0xff) == 0x03) {  // BSRF
      sti(o_pr_, in.pc + 4);
      ld(R0, r(n));
      op2i(SLJIT_ADD32, R0, R0, in.pc + 4);
      st(o_delay_, R0);
    } else if (group == 0) {  // RTS: s_.delay = s_.ea = s_.pr
      ld(R0, o_pr_);
      st(o_ea_, R0);
      st(o_delay_, R0);
    } else {  // JSR (0x0b), JMP (0x2b): s_.delay = s_.ea = s_.r[m]
      if (lo6 == 0x0b) {
        sti(o_pr_, in.pc + 4);
      } else {
        extra = 0;  // MAME charges JMP nothing extra
      }
      ld(R0, r(n));
      st(o_ea_, R0);
      st(o_delay_, R0);
    }
    slot(i, target, extra, p);
  }

  // BT/S, BF/S: taken, as BRA with the slot after; not taken, the slot is the next instruction like any other.
  void emit_cond_delayed(size_t i, Path &p) {
    const Insn &in = insns_[i];
    const bool bt = ((in.op >> 8) & 15) == 13;
    const uint32_t target = in.pc + 4 + static_cast<uint32_t>(static_cast<int8_t>(in.op & 0xff)) * 2;
    const Pc pc{true, in.pc + 2};
    prelude(in, pc, p);
    load_t(R0);
    sljit_jump *not_taken = sljit_emit_cmp(C, (bt ? SLJIT_EQUAL : SLJIT_NOT_EQUAL) | SLJIT_32, REG(R0), IMM(0));
    {
      Path taken = p;
      sti(o_ea_, target);  // s_.delay = s_.ea = target
      slot(i, Pc{true, target}, 1, taken);
    }
    sljit_set_label(not_taken, sljit_emit_label(C));
    const auto executed = static_cast<uint32_t>(i + 1);
    const Pc next{true, in.pc + 2};
    if (!cache_) {
      op2i(SLJIT_SUB32, IC, IC, 1);
      irq_check(executed, next, p);
      stub(executed, kExitNext, next)
          .jumps.push_back(sljit_emit_cmp(C, SLJIT_SIG_LESS_EQUAL | SLJIT_32, REG(IC), IMM(0)));
    } else {
      sljit_emit_op1(C, SLJIT_MOV32, REG(PEND), IMM(0));  // lost, as for BT and BF
      sequence(executed, next);
    }
    // The slot as an ordinary instruction.
    const Insn &s = insns_[i + 1];
    check_written(i + 1, next, p);
    one(s, Pc{true, s.pc + 2}, p);
    const Pc after{true, s.pc + 2};
    if (cache_) {
      act_access(s.op, executed + 1, after);
      sequence(executed + 1, after);
    }
    exit_now(executed + 1, kExitNext, after);
  }

  // A taken delayed branch's slot (insns_[i + 1]), with s_.delay set to the target (`target`, or in memory).
  void slot(size_t i, const Pc &target, int extra, Path &p) {
    const Insn &in = insns_[i];
    const auto executed = static_cast<uint32_t>(i + 1);
    if (!cache_) {
      // run_until can stop between a branch and its slot: s_.pc at the slot, s_.delay the target.
      op2i(SLJIT_SUB32, IC, IC, static_cast<uint32_t>(1 + extra));
      Stub &s = stub(executed, kExitNext, Pc{true, in.pc + 2});
      if (target.known) {
        s.delay = 1;
        s.delay_value = target.value;
      } else {
        s.delay = 2;
      }
      s.jumps.push_back(sljit_emit_cmp(C, SLJIT_SIG_LESS_EQUAL | SLJIT_32, REG(IC), IMM(0)));
    }
    // The slot runs with s_.pc = s_.delay, s_.delay = 0 (a constant target is stored by the slot's first call, if
    // any, or by the exit).
    if (!target.known) {
      ld(R0, o_delay_);
      st(o_pc_, R0);
      sti(o_delay_, 0);
      p.pc_mem = kPcDynamic;
    }
    const Insn &s = insns_[i + 1];
    one(s, target, p);
    if (!cache_) {
      exit_now(executed + 1, kExitNext, target);
    } else {
      take(executed + 1, target);
      exit_now(executed + 1, kExitJump, target);
    }
  }

  // ---- instruction bodies (Sh3's, by name); false when the instruction is handed to the interpreter ----

  // T = Rn <cond> Rm.
  void cmp_rr(uint32_t m, uint32_t n, sljit_s32 cond) {
    ld(R0, r(n));
    ld(R1, r(m));
    t_cmp(cond, REG(R0), REG(R1));
  }

  bool body(uint16_t op, const Pc &pc, Path &p, int &extra) {
    const uint32_t n = (op >> 8) & 15, m = (op >> 4) & 15;
    const uint32_t i8 = op & 0xff;
    switch (op >> 12) {
      case 0: return group0(op, pc, p, extra);
      case 1:  // MOVLS4: ea = Rn + d*4; write_long(ea, Rm)
        ld(R1, r(n));
        op2i(SLJIT_ADD32, R1, R1, (op & 15) * 4);
        st(o_ea_, R1);
        ld(R2, r(m));
        write(4, pc, p);
        return true;
      case 2: return group2(op, pc, p);
      case 3: return group3(op, extra);
      case 4: return group4(op, pc, p, extra);
      case 5:  // MOVLL4: ea = Rm + d*4; Rn = read_long(ea)
        ld(R1, r(m));
        op2i(SLJIT_ADD32, R1, R1, (op & 15) * 4);
        st(o_ea_, R1);
        read(4, pc, p);
        st(r(n), R0);
        return true;
      case 6: return group6(op, pc, p);
      case 7:  // ADDI
        sljit_emit_op2(C, SLJIT_ADD32, M(r(n)), M(r(n)), IMM(static_cast<int8_t>(i8)));
        return true;
      case 8: return group8(op, pc, p);
      case 9: {  // MOVWI: ea = pc + d*2 + 2; Rn = sext16(read_word(ea))
        load_pc(R1, pc);
        op2i(SLJIT_ADD32, R1, R1, i8 * 2 + 2);
        st(o_ea_, R1);
        read(2, pc, p, true);
        st(r(n), R0);
        return true;
      }
      case 12: return group12(op, pc, p, extra);
      case 13: {  // MOVLI: ea = ((pc + 2) & ~3) + d*4; Rn = read_long(ea)
        load_pc(R1, pc);
        op2i(SLJIT_ADD32, R1, R1, 2);
        op2i(SLJIT_AND32, R1, R1, ~3u);
        op2i(SLJIT_ADD32, R1, R1, i8 * 4);
        st(o_ea_, R1);
        read(4, pc, p, true);
        st(r(n), R0);
        return true;
      }
      case 14:  // MOVI
        sti(r(n), static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(i8))));
        return true;
      default: return false;  // 15: floating point, which the SH7709S does not have (report_unimplemented)
    }
  }

  void mov_from(uint32_t n, sljit_sw off) {
    ld(R0, off);
    st(r(n), R0);
  }

  // execute_one_0000 and execute_one_0000_common.
  bool group0(uint16_t op, const Pc &pc, Path &p, int &extra) {
    const uint32_t n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 0xff) {
      case 0x52: case 0x62: case 0x43: case 0x63: case 0xe3: case 0x68: case 0xe8: case 0x4a: case 0xca:
      case 0x93: case 0xa3: case 0xb3:
        return true;  // nothing
      case 0x32: mov_from(n, o_ssr_); return true;
      case 0x42: mov_from(n, o_spc_); return true;
      case 0x3a: case 0xba: mov_from(n, o_sgr_); return true;
      case 0x7a: case 0xfa: mov_from(n, o_dbr_); return true;
      case 0x82: case 0x92: case 0xa2: case 0xb2: case 0xc2: case 0xd2: case 0xe2: case 0xf2:  // STC Rm_BANK
      case 0x83:                                                                              // PREF
      case 0xc3:                                                                              // MOVCA.L
      case 0x38: case 0xb8: case 0x48: case 0xc8: case 0x58: case 0xd8:                       // LDTLB CLRS SETS
      case 0x5a: case 0xda: case 0x6a: case 0xea:                                             // FPUL, FPSCR
        return false;
      default: break;
    }
    switch (op & 0x3f) {
      case 0x02: mov_from(n, o_sr_); return true;
      case 0x04: case 0x14: case 0x24: case 0x34:  // MOVBS0: ea = Rn + R0; write_byte(ea, Rm)
      case 0x05: case 0x15: case 0x25: case 0x35:
      case 0x06: case 0x16: case 0x26: case 0x36: {
        const int size = (op & 3) == 0 ? 1 : (op & 3) == 1 ? 2 : 4;
        ld(R1, r(n));
        ld(R0, r(0));
        op2(SLJIT_ADD32, R1, R1, R0);
        st(o_ea_, R1);
        ld(R2, r(m));
        write(size, pc, p);
        return true;
      }
      case 0x07: case 0x17: case 0x27: case 0x37:  // MULL
        ld(R0, r(n));
        ld(R1, r(m));
        op2(SLJIT_MUL32, R0, R0, R1);
        st(o_macl_, R0);
        extra = 1;
        return true;
      case 0x08: sljit_emit_op2(C, SLJIT_AND32, M(o_sr_), M(o_sr_), IMM(~SH_T)); return true;  // CLRT
      case 0x09: return true;                                                                  // NOP
      case 0x0a: mov_from(n, o_mach_); return true;
      case 0x0c: case 0x1c: case 0x2c: case 0x3c:  // MOVBL0: ea = Rm + R0; Rn = sext8(read_byte(ea))
      case 0x0d: case 0x1d: case 0x2d: case 0x3d:
      case 0x0e: case 0x1e: case 0x2e: case 0x3e: {
        const int size = (op & 3) == 0 ? 1 : (op & 3) == 1 ? 2 : 4;
        ld(R1, r(m));
        ld(R0, r(0));
        op2(SLJIT_ADD32, R1, R1, R0);
        st(o_ea_, R1);
        read(size, pc, p);
        st(r(n), R0);
        return true;
      }
      case 0x12: mov_from(n, o_gbr_); return true;
      case 0x18: sljit_emit_op2(C, SLJIT_OR32, M(o_sr_), M(o_sr_), IMM(SH_T)); return true;  // SETT
      case 0x19: sljit_emit_op2(C, SLJIT_AND32, M(o_sr_), M(o_sr_), IMM(~(SH_M | SH_Q | SH_T))); return true;
      case 0x1a: mov_from(n, o_macl_); return true;
      case 0x22: mov_from(n, o_vbr_); return true;
      case 0x28:  // CLRMAC
        sti(o_mach_, 0);
        sti(o_macl_, 0);
        return true;
      case 0x29: load_t(R0); st(r(n), R0); return true;  // MOVT
      case 0x2a: mov_from(n, o_pr_); return true;
      case 0x0f: case 0x1f: case 0x2f: case 0x3f: return false;  // MAC.L
      default: return true;  // ILLEGAL: nothing
    }
  }

  // op0010.
  bool group2(uint16_t op, const Pc &pc, Path &p) {
    const uint32_t n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 15) {
      case 0: case 1: case 2: {  // MOVBS: ea = Rn; write_byte(ea, Rm)
        const int size = (op & 15) == 0 ? 1 : (op & 15) == 1 ? 2 : 4;
        ld(R1, r(n));
        st(o_ea_, R1);
        ld(R2, r(m));
        write(size, pc, p);
        return true;
      }
      case 3: return true;
      case 4: case 5: case 6: {  // MOVBM: data = Rm; Rn -= 1; write_byte(Rn, data)
        const uint32_t size = (op & 15) == 4 ? 1 : (op & 15) == 5 ? 2 : 4;
        ld(R2, r(m));
        ld(R1, r(n));
        op2i(SLJIT_SUB32, R1, R1, size);
        st(r(n), R1);
        write(static_cast<int>(size), pc, p);
        return true;
      }
      case 7: {  // DIV0S: Q = Rn>>31, M = Rm>>31, T = (Rm ^ Rn)>>31
        ld(R0, r(n));
        ld(R1, r(m));
        ld(R2, o_sr_);
        op2i(SLJIT_AND32, R2, R2, ~(SH_Q | SH_M | SH_T));
        op2(SLJIT_XOR32, R3, R0, R1);
        op2i(SLJIT_LSHR32, R3, R3, 31);
        op2(SLJIT_OR32, R2, R2, R3);
        op2i(SLJIT_LSHR32, R0, R0, 31);
        op2i(SLJIT_SHL32, R0, R0, 8);
        op2(SLJIT_OR32, R2, R2, R0);
        op2i(SLJIT_LSHR32, R1, R1, 31);
        op2i(SLJIT_SHL32, R1, R1, 9);
        op2(SLJIT_OR32, R2, R2, R1);
        st(o_sr_, R2);
        return true;
      }
      case 8: {  // TST: T = (Rn & Rm) == 0
        ld(R0, r(n));
        ld(R1, r(m));
        t_pre();
        sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R0), REG(R1));
        t_post(SLJIT_ZERO);
        return true;
      }
      case 9: case 10: case 11: {  // AND, XOR, OR
        const sljit_s32 o = (op & 15) == 9 ? SLJIT_AND32 : (op & 15) == 10 ? SLJIT_XOR32 : SLJIT_OR32;
        ld(R0, r(m));
        sljit_emit_op2(C, o, M(r(n)), M(r(n)), REG(R0));
        return true;
      }
      case 12: {  // CMPSTR: T = some byte of Rn ^ Rm is zero
        ld(R0, r(n));
        ld(R1, r(m));
        op2(SLJIT_XOR32, R0, R0, R1);
        ld(R2, o_sr_);
        op2i(SLJIT_AND32, R2, R2, ~SH_T);
        for (uint32_t mask : {0xff000000u, 0x00ff0000u, 0x0000ff00u, 0x000000ffu}) {
          sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R0), IMM(mask));
          sljit_emit_op_flags(C, SLJIT_OR32, REG(R2), SLJIT_ZERO);
        }
        st(o_sr_, R2);
        return true;
      }
      case 13:  // XTRCT: Rn = (Rn >> 16) | (Rm << 16)
        ld(R0, r(n));
        ld(R1, r(m));
        op2i(SLJIT_LSHR32, R0, R0, 16);
        op2i(SLJIT_SHL32, R1, R1, 16);
        op2(SLJIT_OR32, R0, R0, R1);
        st(r(n), R0);
        return true;
      case 14: case 15:  // MULU, MULS: MACL = (u16/s16)Rn * (u16/s16)Rm
        ld(R0, r(n));
        ld(R1, r(m));
        sljit_emit_op1(C, (op & 15) == 14 ? SLJIT_MOV32_U16 : SLJIT_MOV32_S16, REG(R0), REG(R0));
        sljit_emit_op1(C, (op & 15) == 14 ? SLJIT_MOV32_U16 : SLJIT_MOV32_S16, REG(R1), REG(R1));
        op2(SLJIT_MUL32, R0, R0, R1);
        st(o_macl_, R0);
        return true;
      default: return false;
    }
  }

  // op0011.
  bool group3(uint16_t op, int &extra) {
    const uint32_t n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 15) {
      case 0: cmp_rr(m, n, SLJIT_EQUAL); return true;
      case 2: cmp_rr(m, n, SLJIT_GREATER_EQUAL); return true;      // CMPHS
      case 3: cmp_rr(m, n, SLJIT_SIG_GREATER_EQUAL); return true;  // CMPGE
      case 6: cmp_rr(m, n, SLJIT_GREATER); return true;            // CMPHI
      case 7: cmp_rr(m, n, SLJIT_SIG_GREATER); return true;        // CMPGT
      case 8:                                                      // SUB
        ld(R0, r(m));
        sljit_emit_op2(C, SLJIT_SUB32, M(r(n)), M(r(n)), REG(R0));
        return true;
      case 12:  // ADD
        ld(R0, r(m));
        sljit_emit_op2(C, SLJIT_ADD32, M(r(n)), M(r(n)), REG(R0));
        return true;
      case 5: case 13: {  // DMULU, DMULS: MACH:MACL = Rn * Rm, 64 bits
        const sljit_s32 ext = (op & 15) == 5 ? SLJIT_MOV_U32 : SLJIT_MOV_S32;
        sljit_emit_op1(C, ext, REG(R0), M(r(n)));
        sljit_emit_op1(C, ext, REG(R1), M(r(m)));
        op2(SLJIT_MUL, R0, R0, R1);
        st(o_macl_, R0);
        sljit_emit_op2(C, SLJIT_LSHR, REG(R0), REG(R0), SLJIT_IMM, 32);
        st(o_mach_, R0);
        extra = 1;
        return true;
      }
      case 10: case 14: {  // SUBC, ADDC: with T as carry in and out
        const bool add = (op & 15) == 14;
        const sljit_s32 o = (add ? SLJIT_ADD32 : SLJIT_SUB32) | SLJIT_SET_CARRY;
        ld(R0, r(n));
        ld(R1, r(m));
        sljit_emit_op2(C, o, REG(R0), REG(R0), REG(R1));
        sljit_emit_op_flags(C, SLJIT_MOV32, REG(R3), SLJIT_CARRY);
        load_t(R1);
        sljit_emit_op2(C, o, REG(R0), REG(R0), REG(R1));
        sljit_emit_op_flags(C, SLJIT_OR32, REG(R3), SLJIT_CARRY);
        st(r(n), R0);
        t_from_bit(R3);
        return true;
      }
      case 4: div1(m, n); return true;
      case 11: case 15: {  // SUBV, ADDV: T = the signed result overflowed
        const bool add = (op & 15) == 15;
        ld(R0, r(n));
        ld(R1, r(m));
        t_pre();
        sljit_emit_op2(C, (add ? SLJIT_ADD32 : SLJIT_SUB32) | SLJIT_SET_OVERFLOW, REG(R0), REG(R0), REG(R1));
        t_post(SLJIT_OVERFLOW);
        st(r(n), R0);
        return true;
      }
      default: return false;  // 1 and 9 are illegal (never reach here)
    }
  }

  // DIV1. Q' = Q (Rn's old top bit) ^ carry ^ M, where the step subtracts Rm when the old Q equals M (carry: the
  // borrow) and adds it otherwise (carry: the carry); T = (Q' == M). Sh3::DIV1's four cases, folded.
  void div1(uint32_t m, uint32_t n) {
    ld(R2, o_sr_);
    ld(R3, r(n));
    sljit_emit_op2(C, SLJIT_LSHR32, REG(R0), REG(R3), SLJIT_IMM, 31);  // Q from Rn's top bit
    op2i(SLJIT_AND32, R1, R2, SH_T);
    op2i(SLJIT_SHL32, R3, R3, 1);
    op2(SLJIT_OR32, R3, R3, R1);  // Rn = Rn << 1 | T
    op2i(SLJIT_AND32, R1, R2, SH_Q | SH_M);
    sljit_jump *sub0 = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R1), IMM(0));
    sljit_jump *sub1 = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R1), IMM(SH_Q | SH_M));
    // Rm as it is now: Rn itself (already shifted) when m == n.
    const sljit_s32 rm = m == n ? R3 : SLJIT_MEM1(SLJIT_S1);
    const sljit_sw rmw = m == n ? 0 : r(m);
    sljit_emit_op2(C, SLJIT_ADD32 | SLJIT_SET_CARRY, REG(R3), REG(R3), rm, rmw);
    sljit_emit_op_flags(C, SLJIT_MOV32, REG(R1), SLJIT_CARRY);
    sljit_jump *join = sljit_emit_jump(C, SLJIT_JUMP);
    sljit_label *sub = sljit_emit_label(C);
    sljit_set_label(sub0, sub);
    sljit_set_label(sub1, sub);
    sljit_emit_op2(C, SLJIT_SUB32 | SLJIT_SET_CARRY, REG(R3), REG(R3), rm, rmw);
    sljit_emit_op_flags(C, SLJIT_MOV32, REG(R1), SLJIT_CARRY);
    sljit_set_label(join, sljit_emit_label(C));
    st(r(n), R3);
    op2(SLJIT_XOR32, R0, R0, R1);  // Q ^ carry
    sljit_emit_op2(C, SLJIT_LSHR32, REG(R1), REG(R2), SLJIT_IMM, 9);
    op2i(SLJIT_AND32, R1, R1, 1);  // M
    op2(SLJIT_XOR32, R0, R0, R1);  // Q'
    op2(SLJIT_XOR32, R1, R1, R0);
    op2i(SLJIT_XOR32, R1, R1, 1);  // T = !(Q' ^ M)
    op2i(SLJIT_AND32, R2, R2, ~(SH_Q | SH_T));
    op2i(SLJIT_SHL32, R0, R0, 8);
    op2(SLJIT_OR32, R2, R2, R0);
    op2(SLJIT_OR32, R2, R2, R1);
    st(o_sr_, R2);
  }

  // SHAD, SHLD: Rm >= 0 shifts left by Rm & 31; otherwise right by 32 - (Rm & 31) (all of it when that is 32),
  // done as a shift by ~Rm & 31 and one more.
  void shift_dynamic(uint32_t m, uint32_t n, bool arithmetic) {
    ld(R0, r(n));
    ld(R1, r(m));
    sljit_jump *right = sljit_emit_cmp(C, SLJIT_SIG_LESS | SLJIT_32, REG(R1), IMM(0));
    op2i(SLJIT_AND32, R1, R1, 31);
    op2(SLJIT_SHL32, R0, R0, R1);
    sljit_jump *join = sljit_emit_jump(C, SLJIT_JUMP);
    sljit_set_label(right, sljit_emit_label(C));
    op2i(SLJIT_XOR32, R1, R1, ~0u);
    op2i(SLJIT_AND32, R1, R1, 31);
    const sljit_s32 sh = arithmetic ? SLJIT_ASHR32 : SLJIT_LSHR32;
    op2(sh, R0, R0, R1);
    op2i(sh, R0, R0, 1);
    sljit_set_label(join, sljit_emit_label(C));
    st(r(n), R0);
  }

  // execute_one_4000 and execute_one_4000_common.
  bool group4(uint16_t op, const Pc &pc, Path &p, int &extra) {
    const uint32_t n = (op >> 8) & 15;
    const uint32_t lo8 = op & 0xff;
    switch (lo8) {
      case 0x42: case 0x46: case 0x4a: case 0x53: case 0x57: case 0x5e: case 0x63: case 0x67: case 0x6e:
      case 0x82: case 0x86: case 0x8a: case 0x92: case 0x96: case 0x9a: case 0xa2: case 0xa6: case 0xaa:
      case 0xc2: case 0xc6: case 0xca: case 0xd2: case 0xd6: case 0xda: case 0xe2: case 0xe6: case 0xea:
        return true;  // ILLEGAL: nothing
      case 0x3e: ld(R0, r(n)); st(o_ssr_, R0); return true;  // LDC Rn,SSR
      case 0x4e: ld(R0, r(n)); st(o_spc_, R0); return true;  // LDC Rn,SPC
      default: break;
    }
    if ((lo8 & 15) == 0x0c || (lo8 & 15) == 0x0d) {  // SHAD, SHLD
      shift_dynamic((op >> 4) & 15, n, (lo8 & 15) == 0x0c);
      return true;
    }
    if ((lo8 & 0x8f) == 0x8e || (lo8 & 0x8f) == 0x83 || (lo8 & 0x8f) == 0x87) return false;  // banked registers
    switch (lo8) {
      case 0x32: case 0x33: case 0x37: case 0x43: case 0x47: case 0x52: case 0x56: case 0x5a: case 0x62: case 0x66:
      case 0x6a: case 0xf2: case 0xf6: case 0xfa:
        return false;  // SGR, SSR, SPC, DBR to and from memory; FPUL, FPSCR; LDC Rn,DBR
      default: break;
    }
    switch (op & 0x3f) {
      case 0x00: case 0x20: shift_t(n, true, SLJIT_SHL32); return true;   // SHLL, SHAL
      case 0x01: shift_t(n, false, SLJIT_LSHR32); return true;            // SHLR
      case 0x21: shift_t(n, false, SLJIT_ASHR32); return true;            // SHAR
      case 0x04: shift_t(n, true, SLJIT_ROTL32); return true;             // ROTL
      case 0x05: shift_t(n, false, SLJIT_ROTR32); return true;            // ROTR
      case 0x24: {  // ROTCL: temp = Rn >> 31; Rn = (Rn << 1) | T; T = temp
        ld(R0, r(n));
        load_t(R1);
        op2i(SLJIT_LSHR32, R3, R0, 31);
        op2i(SLJIT_SHL32, R0, R0, 1);
        op2(SLJIT_OR32, R0, R0, R1);
        st(r(n), R0);
        t_from_bit(R3);
        return true;
      }
      case 0x25: {  // ROTCR: temp = T << 31; T = Rn & 1; Rn = (Rn >> 1) | temp
        ld(R0, r(n));
        load_t(R1);
        op2i(SLJIT_SHL32, R1, R1, 31);
        op2i(SLJIT_AND32, R3, R0, 1);
        op2i(SLJIT_LSHR32, R0, R0, 1);
        op2(SLJIT_OR32, R0, R0, R1);
        st(r(n), R0);
        t_from_bit(R3);
        return true;
      }
      case 0x08: shift(n, SLJIT_SHL32, 2); return true;
      case 0x09: shift(n, SLJIT_LSHR32, 2); return true;
      case 0x18: shift(n, SLJIT_SHL32, 8); return true;
      case 0x19: shift(n, SLJIT_LSHR32, 8); return true;
      case 0x28: shift(n, SLJIT_SHL32, 16); return true;
      case 0x29: shift(n, SLJIT_LSHR32, 16); return true;
      case 0x02: push(n, o_mach_, pc, p); return true;                // STSMMACH
      case 0x12: push(n, o_macl_, pc, p); return true;                // STSMMACL
      case 0x22: push(n, o_pr_, pc, p); return true;                  // STSMPR
      case 0x03: push(n, o_sr_, pc, p); extra = 1; return true;       // STCMSR
      case 0x13: push(n, o_gbr_, pc, p); extra = 1; return true;      // STCMGBR
      case 0x23: push(n, o_vbr_, pc, p); extra = 1; return true;      // STCMVBR
      case 0x06: pop(n, o_mach_, pc, p); return true;                 // LDSMMACH
      case 0x16: pop(n, o_macl_, pc, p); return true;                 // LDSMMACL
      case 0x26: pop(n, o_pr_, pc, p); return true;                   // LDSMPR
      case 0x17: pop(n, o_gbr_, pc, p); extra = 2; return true;       // LDCMGBR
      case 0x27: pop(n, o_vbr_, pc, p); extra = 2; return true;       // LDCMVBR
      case 0x0a: ld(R0, r(n)); st(o_mach_, R0); return true;          // LDSMACH
      case 0x1a: ld(R0, r(n)); st(o_macl_, R0); return true;          // LDSMACL
      case 0x2a: ld(R0, r(n)); st(o_pr_, R0); return true;            // LDSPR
      case 0x1e: ld(R0, r(n)); st(o_gbr_, R0); return true;           // LDCGBR
      case 0x2e: ld(R0, r(n)); st(o_vbr_, R0); return true;           // LDCVBR
      case 0x10: {                                                    // DT: Rn--; T = Rn == 0
        t_pre();
        sljit_emit_op2(C, SLJIT_SUB32 | SLJIT_SET_Z, REG(R0), M(r(n)), IMM(1));
        t_post(SLJIT_ZERO);
        st(r(n), R0);
        return true;
      }
      case 0x11: ld(R0, r(n)); t_cmp(SLJIT_SIG_GREATER_EQUAL, REG(R0), IMM(0)); return true;  // CMPPZ
      case 0x15: ld(R0, r(n)); t_cmp(SLJIT_SIG_GREATER, REG(R0), IMM(0)); return true;        // CMPPL
      case 0x1b: {  // TAS: ea = Rn; temp = read_byte(ea); T = temp == 0; write_byte(ea, temp | 0x80)
        ld(R1, r(n));
        st(o_ea_, R1);
        read(1, pc, p);
        sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R0), REG(R0));
        t_cmp(SLJIT_EQUAL, REG(R0), IMM(0));
        op2i(SLJIT_OR32, R2, R0, 0x80);
        ld(R1, o_ea_);
        write(1, pc, p);
        extra = 3;
        return true;
      }
      case 0x0f: case 0x1f: case 0x2f: case 0x3f: return false;  // MAC.W
      default: return true;  // ILLEGAL: nothing
    }
  }

  // T = the bit shifted out (bit 31 when `left`, else bit 0); Rn = Rn <op> 1.
  void shift_t(uint32_t n, bool left, sljit_s32 o) {
    ld(R0, r(n));
    if (left)
      op2i(SLJIT_LSHR32, R3, R0, 31);
    else
      op2i(SLJIT_AND32, R3, R0, 1);
    op2i(o, R0, R0, 1);
    st(r(n), R0);
    t_from_bit(R3);
  }
  void shift(uint32_t n, sljit_s32 o, uint32_t by) { sljit_emit_op2(C, o, M(r(n)), M(r(n)), IMM(by)); }
  // STS.L/STC.L x,@-Rn: Rn -= 4; ea = Rn; write_long(ea, x)
  void push(uint32_t n, sljit_sw from, const Pc &pc, Path &p) {
    ld(R1, r(n));
    op2i(SLJIT_SUB32, R1, R1, 4);
    st(r(n), R1);
    st(o_ea_, R1);
    ld(R2, from);
    write(4, pc, p);
  }
  // LDS.L/LDC.L @Rn+,x: ea = Rn; x = read_long(ea); Rn += 4
  void pop(uint32_t n, sljit_sw to, const Pc &pc, Path &p) {
    ld(R1, r(n));
    st(o_ea_, R1);
    read(4, pc, p);
    st(to, R0);
    sljit_emit_op2(C, SLJIT_ADD32, M(r(n)), M(r(n)), IMM(4));
  }

  // op0110.
  bool group6(uint16_t op, const Pc &pc, Path &p) {
    const uint32_t n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 15) {
      case 0: case 1: case 2: {  // MOVBL: ea = Rm; Rn = sext8(read_byte(ea))
        const int size = (op & 15) == 0 ? 1 : (op & 15) == 1 ? 2 : 4;
        ld(R1, r(m));
        st(o_ea_, R1);
        read(size, pc, p);
        st(r(n), R0);
        return true;
      }
      case 3: mov_from(n, r(m)); return true;
      case 4: case 5: case 6: {  // MOVBP: Rn = sext8(read_byte(Rm)); if (n != m) Rm += 1
        const uint32_t size = (op & 15) == 4 ? 1 : (op & 15) == 5 ? 2 : 4;
        ld(R1, r(m));
        read(static_cast<int>(size), pc, p);
        st(r(n), R0);
        if (n != m) sljit_emit_op2(C, SLJIT_ADD32, M(r(m)), M(r(m)), IMM(size));
        return true;
      }
      case 7:  // NOT
        ld(R0, r(m));
        op2i(SLJIT_XOR32, R0, R0, 0xffffffffu);
        st(r(n), R0);
        return true;
      case 8:  // SWAPB: Rn = (Rm & 0xffff0000) | ((Rm & 0xff) << 8) | ((Rm >> 8) & 0xff)
        ld(R0, r(m));
        op2i(SLJIT_AND32, R1, R0, 0xffff0000u);
        op2i(SLJIT_AND32, R2, R0, 0xff);
        op2i(SLJIT_SHL32, R2, R2, 8);
        op2(SLJIT_OR32, R1, R1, R2);
        op2i(SLJIT_LSHR32, R0, R0, 8);
        op2i(SLJIT_AND32, R0, R0, 0xff);
        op2(SLJIT_OR32, R0, R0, R1);
        st(r(n), R0);
        return true;
      case 9:  // SWAPW
        ld(R0, r(m));
        op2i(SLJIT_ROTL32, R0, R0, 16);
        st(r(n), R0);
        return true;
      case 10: {  // NEGC: temp = Rm; Rn = 0 - temp - T; T = temp || T
        ld(R0, r(m));
        load_t(R1);
        sljit_emit_op2(C, SLJIT_SUB32, REG(R3), IMM(0), REG(R0));
        op2(SLJIT_SUB32, R3, R3, R1);
        st(r(n), R3);
        op2(SLJIT_OR32, R0, R0, R1);
        t_cmp(SLJIT_NOT_EQUAL, REG(R0), IMM(0));
        return true;
      }
      case 11:  // NEG
        ld(R0, r(m));
        sljit_emit_op2(C, SLJIT_SUB32, REG(R0), IMM(0), REG(R0));
        st(r(n), R0);
        return true;
      case 12: case 13: case 14: case 15: {  // EXTUB, EXTUW, EXTSB, EXTSW
        static constexpr sljit_s32 kOps[] = {SLJIT_MOV32_U8, SLJIT_MOV32_U16, SLJIT_MOV32_S8, SLJIT_MOV32_S16};
        ld(R0, r(m));
        sljit_emit_op1(C, kOps[(op & 15) - 12], REG(R0), REG(R0));
        st(r(n), R0);
        return true;
      }
      default: return false;
    }
  }

  // op1000 (the branches are emit_cond and emit_cond_delayed's).
  bool group8(uint16_t op, const Pc &pc, Path &p) {
    const uint32_t m = (op >> 4) & 15, d = op & 15;
    switch ((op >> 8) & 15) {
      case 0: case 1: {  // MOVBS4, MOVWS4: ea = Rm + d*size; write(ea, R0)
        const uint32_t size = ((op >> 8) & 15) == 0 ? 1 : 2;
        ld(R1, r(m));
        op2i(SLJIT_ADD32, R1, R1, d * size);
        st(o_ea_, R1);
        ld(R2, r(0));
        write(static_cast<int>(size), pc, p);
        return true;
      }
      case 4: case 5: {  // MOVBL4, MOVWL4: ea = Rm + d*size; R0 = sext(read(ea))
        const uint32_t size = ((op >> 8) & 15) == 4 ? 1 : 2;
        ld(R1, r(m));
        op2i(SLJIT_ADD32, R1, R1, d * size);
        st(o_ea_, R1);
        read(static_cast<int>(size), pc, p);
        st(r(0), R0);
        return true;
      }
      case 8:  // CMPIM: T = R0 == sext8(i)
        ld(R0, r(0));
        t_cmp(SLJIT_EQUAL, REG(R0), IMM(static_cast<int8_t>(op & 0xff)));
        return true;
      default: return false;
    }
  }

  // op1100 (TRAPA ends a block).
  bool group12(uint16_t op, const Pc &pc, Path &p, int &extra) {
    const uint32_t i = op & 0xff;
    const uint32_t sub = (op >> 8) & 15;
    switch (sub) {
      case 0: case 1: case 2: {  // MOVBSG...: ea = GBR + d*size; write(ea, R0)
        const uint32_t size = 1u << sub;
        ld(R1, o_gbr_);
        op2i(SLJIT_ADD32, R1, R1, i * size);
        st(o_ea_, R1);
        ld(R2, r(0));
        write(static_cast<int>(size), pc, p);
        return true;
      }
      case 4: case 5: case 6: {  // MOVBLG...: ea = GBR + d*size; R0 = sext(read(ea))
        const uint32_t size = 1u << (sub - 4);
        ld(R1, o_gbr_);
        op2i(SLJIT_ADD32, R1, R1, i * size);
        st(o_ea_, R1);
        read(static_cast<int>(size), pc, p);
        st(r(0), R0);
        return true;
      }
      case 7:  // MOVA: ea = ((pc + 2) & ~3) + d*4; R0 = ea
        load_pc(R0, pc);
        op2i(SLJIT_ADD32, R0, R0, 2);
        op2i(SLJIT_AND32, R0, R0, ~3u);
        op2i(SLJIT_ADD32, R0, R0, i * 4);
        st(o_ea_, R0);
        st(r(0), R0);
        return true;
      case 8:  // TSTI: T = (i & R0) == 0
        ld(R0, r(0));
        t_pre();
        sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R0), IMM(i));
        t_post(SLJIT_ZERO);
        return true;
      case 9: sljit_emit_op2(C, SLJIT_AND32, M(r(0)), M(r(0)), IMM(i)); return true;  // ANDI
      case 10: sljit_emit_op2(C, SLJIT_XOR32, M(r(0)), M(r(0)), IMM(i)); return true;  // XORI
      case 11:  // ORI, with MAME's two extra cycles
        sljit_emit_op2(C, SLJIT_OR32, M(r(0)), M(r(0)), IMM(i));
        extra = 2;
        return true;
      case 12: case 13: case 14: case 15: {  // TSTM, ANDM, XORM, ORM: ea = GBR + R0
        ld(R1, o_gbr_);
        ld(R0, r(0));
        op2(SLJIT_ADD32, R1, R1, R0);
        st(o_ea_, R1);
        read(1, pc, p);
        sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R0), REG(R0));
        if (sub == 12) {  // T = (i & byte) == 0
          t_pre();
          sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R0), IMM(i));
          t_post(SLJIT_ZERO);
          extra = 2;
          return true;
        }
        const sljit_s32 o = sub == 13 ? SLJIT_AND32 : sub == 14 ? SLJIT_XOR32 : SLJIT_OR32;
        op2i(o, R2, R0, i);
        ld(R1, o_ea_);
        write(1, pc, p);
        extra = sub == 15 ? 0 : 2;
        return true;
      }
      default: return false;
    }
  }

  sljit_compiler *C;
  Sh3 &cpu_;
  Block &block_;
  const std::vector<Insn> &insns_;
  const bool cache_;
  std::vector<uint32_t> flushes_;
  std::vector<Stub> stubs_;
  std::vector<uint8_t> handed_;
  sljit_sw o_r_ = 0, o_pc_ = 0, o_pr_ = 0, o_sr_ = 0, o_gbr_ = 0, o_vbr_ = 0, o_mach_ = 0, o_macl_ = 0, o_ea_ = 0;
  sljit_sw o_delay_ = 0, o_ssr_ = 0, o_spc_ = 0, o_sgr_ = 0, o_dbr_ = 0, o_icount_ = 0, o_test_irq_ = 0;
  sljit_sw o_pending_ = 0, o_drc_pc_ = 0, o_arg0_ = 0;
};

#undef M
#undef IMM
#undef REG

}  // namespace

const uint8_t *Cv1kCodeMemory::code(uint32_t phys, bool &writable) const {
  if ((phys & ~7u) == idle_ram_ || ((phys + 1) & ~7u) == idle_ram_) return nullptr;
  if (phys - kRamBase < kRamSize - 1) {
    writable = true;
    return ram_.data() + (phys - kRamBase);
  }
  // Cv1kBus::read16: rom_[a % rom_.size()] for a below 0x3FFFFF.
  if (phys < 0x400000 - 1 && !rom_.empty()) {
    const size_t at = phys % rom_.size();
    if (at + 1 >= rom_.size()) return nullptr;
    writable = false;
    return rom_.data() + at;
  }
  return nullptr;
}

std::unique_ptr<Block> Translator::translate(Sh3 &cpu, uint32_t pc, int limit) {
  auto block = std::make_unique<Block>();
  block->pc = pc;
  block->phys = pc & SH34_AM;
  block->cache_timing = A::cache_timing(cpu);
  if (pc >= 0xe0000000 || (pc & 1)) return block;

  // The instructions: up to a branch and its slot, an instruction left to the interpreter's loop, the limit, or
  // memory the block cannot read from (another region, or not contiguous with its start).
  std::vector<Insn> insns;
  const uint8_t *host0 = nullptr;
  bool writable0 = false;
  auto fetch = [&](size_t i, uint16_t &op) {
    const uint32_t at = pc + static_cast<uint32_t>(2 * i);
    if (at >= 0xe0000000) return false;
    bool w = false;
    const uint8_t *p = code_.code(at & SH34_AM, w);
    if (!p) return false;
    if (i == 0) {
      host0 = p;
      writable0 = w;
    } else if (p != host0 + 2 * i || w != writable0) {
      return false;
    }
    op = static_cast<uint16_t>((p[0] << 8) | p[1]);
    return true;
  };
  for (size_t i = 0; i < static_cast<size_t>(limit); ++i) {
    uint16_t op = 0;
    if (!fetch(i, op)) break;
    const Cls cls = classify(op);
    if (cls == kTerm) break;
    if (cls == kDelayed || cls == kCondDelayed) {
      uint16_t slot = 0;
      if (!fetch(i + 1, slot) || classify(slot) != kOp) break;  // the branch goes to the interpreter
      insns.push_back({pc + static_cast<uint32_t>(2 * i), op, cls});
      insns.push_back({pc + static_cast<uint32_t>(2 * i + 2), slot, kOp});
      break;
    }
    insns.push_back({pc + static_cast<uint32_t>(2 * i), op, cls});
    if (cls == kCond) break;
  }
  if (insns.empty()) return block;
  block->count = static_cast<uint16_t>(insns.size());
  block->bytes = static_cast<uint32_t>(2 * insns.size());
  block->writable = writable0;
  block->host = host0;
  block->copy.assign(host0, host0 + block->bytes);
  for (const Insn &in : insns) block->ops.push_back(in.op);

  sljit_compiler *c = sljit_create_compiler(nullptr);
  if (!c) return block;
  Emitter e(c, cpu, *block, insns);
  if (!e.emit()) {
    sljit_free_compiler(c);
    return block;
  }
  void *code = memory_.generate(c);
  sljit_free_compiler(c);
  if (!code) return nullptr;  // the code memory is full
  block->code = reinterpret_cast<BlockCode>(code);
  block->handed = e.handed();
  int handed = 0;
  for (uint8_t h : block->handed) handed += h;
  block->translated = static_cast<uint16_t>(block->count - handed);
  return block;
}

}  // namespace ibara::recomp
