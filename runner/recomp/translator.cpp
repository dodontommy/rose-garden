// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// The instructions' meaning, cycle charges and the cache timing's model are runner/sh3.cpp's (adapted from MAME 0.289's
// sh.cpp, sh4.cpp, sh_fe.cpp, sh4fe.cpp and sh7709s.cpp), written here as machine code instead of C++. Each body below
// names the Sh3 body it stands for; README.md says what a block promises and how ibara-recomp-check proves it.
#include "translator.h"

#include <cstddef>
#include <cstring>
#include <functional>

#include "cache_layout.h"
#include "drc_ops.h"
#include "engine.h"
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
constexpr uint32_t SH_T = 0x001, SH_Q = 0x100, SH_M = 0x200, SH_BL = 0x10000000;

// ---- What generated code calls ----

// Whether a write to `a` of `size` bytes reached plain RAM (Sh3::write_* by direct_write's rule), and where.
bool ram_write(const Sh3Bus::Direct &d, uint32_t a, uint32_t size, uint32_t &phys) {
  phys = a >= 0xe0000000 ? a : a & SH34_AM;
  const uint32_t off = phys - d.ram_base;
  return d.ram && off < d.ram_size && d.ram_size - off >= size;
}

// After a write the block made through the interpreter's accessors: one into RAM may have changed code (the engine
// marks the blocks it covers, and the running block leaves if it was its own); one to the DMAC's registers may have
// started a DMA into RAM (every block from RAM is compared again before it next runs, the running one at once).
void note_write(BlockContext *c, uint32_t a, uint32_t size) {
  uint32_t phys = 0;
  if (ram_write(c->engine->direct(), a, size, phys))
    c->engine->code_write(phys, size);
  else if (may_reach_ram(phys))
    c->engine->device_write();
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
  note_write(c, a, 1);
}
void SLJIT_FUNC h_wr16(BlockContext *c, sljit_u32 a, sljit_u32 d) {
  A::write_word(*c->cpu, a, static_cast<uint16_t>(d));
  note_write(c, a, 2);
}
void SLJIT_FUNC h_wr32(BlockContext *c, sljit_u32 a, sljit_u32 d) {
  A::write_long(*c->cpu, a, d);
  note_write(c, a, 4);
}
// A write the machine code made itself into a region of RAM that holds some block's code.
void SLJIT_FUNC h_code_write(BlockContext *c, sljit_u32 a, sljit_u32 size) {
  ++c->engine->stats().code_writes;
  c->engine->code_write(a & SH34_AM, size);
}
// Sh7709sCache::access_penalty for a data access the machine code made itself (drc_access with arg0_ = a).
sljit_u32 SLJIT_FUNC h_penalty(BlockContext *c, sljit_u32 a, sljit_u32 write) {
  return A::cache(*c->cpu).access_penalty(a, write != 0);
}
// sh7709s_device::generate_group_0/4/15: cfunc_drc_update_icache before the instruction (Stepper::step_cache); the
// cycles it costs are returned. The first without the tick (the machine code did it).
sljit_u32 SLJIT_FUNC h_icache_penalty(BlockContext *c) {
  return A::cache(*c->cpu).access_penalty(A::drc_pc(*c->cpu), false);
}
sljit_u32 SLJIT_FUNC h_icache(BlockContext *c) {
  A::cache(*c->cpu).update_icache_tick();
  return A::cache(*c->cpu).access_penalty(A::drc_pc(*c->cpu), false);
}
// Interpreter timing, after an instruction outside a delay slot with test_irq_ set: run_until's check_pending_irq.
// Whether it took an interrupt (an interrupt taken sets SR.BL; with BL set none is taken).
sljit_u32 SLJIT_FUNC h_irq(BlockContext *c) {
  Sh3 &cpu = *c->cpu;
  const uint32_t before = A::s(cpu).sr & SH_BL;
  A::check_pending_irq(cpu);
  return !before && (A::s(cpu).sr & SH_BL) ? 1 : 0;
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
  c->engine->count_handed(op);
  // One that may write memory may have changed any code, through RAM or a device.
  if (may_write(op)) c->engine->device_write();
}
// The next block for a link whose cell does not hold it (Engine::link): its body, or null for the engine to go on.
const void *SLJIT_FUNC h_link(BlockContext *c, Link *link, sljit_u32 pc) { return c->engine->link(*link, pc); }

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

// ---- The cache timing's walk over the code model, worked out when translating ----

// What run_until_cache does after an instruction outside a delay slot whose code model entry is `at` (the pending
// cycles' subtraction at a sequence end is the emitter's): go on to the next entry, or end the pass with the jump
// through the hash table or the check of the head reached. `next` is the instruction after it in the block, if any.
struct Walk {
  enum Kind { kContinue, kJump, kValidate } kind;
  uint32_t at;  // the next entry (kContinue, kValidate)
  bool end;     // the entry ends its sequence (the gathered cycles are taken off first)
};

Walk walk_after(const ShDrcCode &code, uint32_t at, uint32_t next_pc, const Insn *next) {
  const ShDrcCode::Desc &d = code.desc(at);
  if (!(d.flags & ShDrcCode::kEndSequence)) return {Walk::kContinue, at + 1, false};
  uint32_t following = 0;
  if (!code.next(at, following) || code.desc(following).pc != next_pc ||
      (code.desc(following).flags & ShDrcCode::kRedirect))
    return {Walk::kJump, 0, true};
  if (!(code.desc(following).flags & ShDrcCode::kValidate)) return {Walk::kContinue, following, true};
  // generate_checksum_block: the head's opcode must still be in memory. When the head is the block's next
  // instruction, memory holds the block's own opcode (the block leaves as soon as its code may have changed).
  if (next && next->pc == next_pc && code.desc(following).opcode == next->op)
    return {Walk::kContinue, following, true};
  return {Walk::kValidate, following, true};
}

// ---- Registers ----

// The SH-3 registers a block may hold in host registers.
enum Slot : int { kSR = 16, kPR, kGBR, kMACH, kMACL, kSlots };

// How often each slot is named by an instruction (for choosing which to hold): an approximation that only steers the
// choice.
void count_uses(uint16_t op, int *n_uses) {
  const uint32_t n = (op >> 8) & 15, m = (op >> 4) & 15, g = op >> 12;
  switch (g) {
    case 0: case 2: case 3: case 6:
      n_uses[n] += 1;
      n_uses[m] += 1;
      break;
    case 1: case 5:
      n_uses[n] += 1;
      n_uses[m] += 1;
      break;
    case 4: n_uses[n] += 1; break;
    case 7: case 9: case 13: case 14: n_uses[n] += 1; break;
    case 8: n_uses[m] += 1; n_uses[0] += 1; break;
    case 12: n_uses[0] += 1; break;
    default: break;
  }
  if (g == 0 && ((op & 0xf) >= 4 && (op & 0xf) <= 6)) n_uses[0] += 1;
  if (g == 0 && ((op & 0xf) >= 0xc && (op & 0xf) <= 0xe)) n_uses[0] += 1;
  if (g == 2 || g == 3 || g == 4 || g == 8 || (g == 6 && (op & 15) == 10)) n_uses[kSR] += 2;
  if (g == 12 && (op & 0xf00) == 0x800) n_uses[kSR] += 2;
  if (g == 12 && ((op >> 8) & 15) != 7 && ((op >> 8) & 15) < 8) n_uses[kGBR] += 1;
  if (g == 12 && ((op >> 8) & 15) >= 12) n_uses[kGBR] += 1;
  if (g == 11 || (g == 4 && (op & 0xff) == 0x0b) || (g == 0 && (op & 0x3f) == 0x0b)) n_uses[kPR] += 1;
  if (g == 4 && ((op & 0xff) == 0x22 || (op & 0xff) == 0x26 || (op & 0xff) == 0x2a)) n_uses[kPR] += 1;
  if (g == 0 && (op & 0x3f) == 0x2a) n_uses[kPR] += 1;
}

// ---- The emitter ----

constexpr sljit_s32 CPU = SLJIT_S0, IC = SLJIT_S1, PEND = SLJIT_S2;
constexpr sljit_s32 R0 = SLJIT_R0, R1 = SLJIT_R1, R2 = SLJIT_R2;
constexpr int kSaveds = SLJIT_NUMBER_OF_SAVED_REGISTERS < 8 ? SLJIT_NUMBER_OF_SAVED_REGISTERS : 8;
constexpr int kScratches =
    SLJIT_NUMBER_OF_REGISTERS - kSaveds < 7 ? SLJIT_NUMBER_OF_REGISTERS - kSaveds : 7;
static_assert(kSaveds >= 4 && kScratches >= 3);

// The SH-3 PC as the interpreter holds it while an instruction runs: the instruction's address plus 2, or in a delay
// slot the branch target (a constant, or held in memory for a register branch).
struct Pc {
  bool known;
  uint32_t value;
};

// What the code emitted so far on one path leaves where, for the code after it.
struct State {
  uint32_t loaded = 0;  // slots whose host register holds their value
  uint32_t dirty = 0;   // of those, the ones memory does not hold yet
  bool irq_maybe = true;       // interpreter timing: test_irq_ may be set (nothing has looked since the last call)
  bool written_maybe = false;  // the context's code_written may be set
  uint64_t pc_mem = 0;         // what s_.pc holds in memory: a constant, or kPcDynamic
  // Cache timing: the gathered cycles are PEND (when pend_dyn) plus pend_k; `at` is the code model's position.
  bool pend_dyn = true;
  uint32_t pend_k = 0;
  uint32_t at = 0;
  bool drc_known = false;  // drc_pc_ holds drc_value (stored by a PC flush in this block)
  uint32_t drc_value = 0;
  // Cache timing: an icache update has run since drc_pc_ last changed, and nothing since could have touched the cache
  // model (no access, no call): drc_pc_'s line, if cacheable, is in the first way holding it and the one used last.
  bool icache_mru = false;
};
constexpr uint64_t kPcDynamic = ~uint64_t{0};

struct Stub {
  std::vector<sljit_jump *> jumps;
  uint32_t executed = 0;
  Exit exit = kExitNext;
  Pc pc{true, 0};
  int delay = 0;  // 0: s_.delay stays 0; 1: the constant below; 2: already in memory
  uint32_t delay_value = 0;
  bool write_back = true;  // false: memory holds the registers already and must not be written over
  State st;
};

// Operands.
#define M(off) SLJIT_MEM1(CPU), static_cast<sljit_sw>(off)
#define ABS(p) SLJIT_MEM0(), reinterpret_cast<sljit_sw>(p)
#define IMM(v) SLJIT_IMM, static_cast<sljit_sw>(static_cast<int32_t>(static_cast<uint32_t>(v)))
#define IMMW(v) SLJIT_IMM, static_cast<sljit_sw>(v)
#define REG(r) (r), 0

struct Opnd {
  sljit_s32 r;
  sljit_sw w;
};

class Emitter {
 public:
  Emitter(sljit_compiler *c, Sh3 &cpu, Block &block, const std::vector<Insn> &insns, const TranslatorEnv &env)
      : C(c), cpu_(cpu), block_(block), insns_(insns), env_(env), ctx_(env.ctx), cache_(A::cache_timing(cpu)),
        handed_(insns.size(), 0) {
    auto &s = A::s(cpu);
    for (int i = 0; i < 16; ++i) slot_off_[i] = A::offset(cpu, &s.r[i]);
    slot_off_[kSR] = A::offset(cpu, &s.sr);
    slot_off_[kPR] = A::offset(cpu, &s.pr);
    slot_off_[kGBR] = A::offset(cpu, &s.gbr);
    slot_off_[kMACH] = A::offset(cpu, &s.mach);
    slot_off_[kMACL] = A::offset(cpu, &s.macl);
    o_pc_ = A::offset(cpu, &s.pc);
    o_vbr_ = A::offset(cpu, &s.vbr);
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
    cache_model_ = reinterpret_cast<uint8_t *>(&A::cache(cpu));
    flushes_ = A::pc_flushes(cpu);
    const Sh3Bus::Direct &d = env.direct;
    // Work RAM reached by the machine code itself: a power-of-two size at an aligned base below the on-chip area.
    ram_ok_ = d.ram && d.ram_size >= 0x10000 && (d.ram_size & (d.ram_size - 1)) == 0 &&
              (d.ram_base & (d.ram_size - 1)) == 0 && d.ram_base < 0x20000000 && d.ram_written && env.code_map;
    choose_registers();
  }

  bool emit() {
    if (sljit_emit_enter(C, 0, SLJIT_ARGS1V(P), kScratches, kSaveds, 0) != SLJIT_SUCCESS) return false;
    sljit_emit_op1(C, SLJIT_MOV_P, REG(CPU), IMMW(reinterpret_cast<sljit_sw>(&cpu_)));
    sljit_emit_op1(C, SLJIT_MOV32, REG(IC), M(o_icount_));
    if (cache_) sljit_emit_op1(C, SLJIT_MOV32, REG(PEND), M(o_pending_));
    body_ = sljit_emit_label(C);
    // A block that may branch back to its own start goes first to the check below whether it can loop in place.
    sljit_jump *to_loop = loops_to_itself() ? sljit_emit_jump(C, SLJIT_JUMP) : nullptr;
    sljit_label *plain = label();
    State st;
    st.pc_mem = insns_[0].pc;
    st.at = block_.at;
    run(st);
    if (to_loop) sljit_set_label(to_loop, self_cell_ && !impure_ ? emit_loop(plain) : plain);
    // Out-of-line paths may add exits; exits add nothing.
    for (size_t k = 0; k < deferred_.size(); ++k) {
      const std::function<void()> f = std::move(deferred_[k]);
      f();
    }
    for (Stub &s : stubs_) {
      sljit_label *l = sljit_emit_label(C);
      for (sljit_jump *j : s.jumps) sljit_set_label(j, l);
      emit_exit(s);
    }
    return sljit_get_compiler_error(C) == SLJIT_SUCCESS;
  }

  const std::vector<uint8_t> &handed() const { return handed_; }
  sljit_label *body() const { return body_; }
  // The instructions the code holds (fewer than given when the walk ended the block early).
  size_t emitted() const { return emitted_; }

 private:
  // ---- registers ----

  void choose_registers() {
    int uses[kSlots] = {};
    for (const Insn &in : insns_) count_uses(in.op, uses);
    for (int &h : host_) h = -1;
    // Saved registers first (they survive calls), then scratch ones (written back and loaded again around a call).
    std::vector<std::pair<sljit_s32, bool>> free;
    for (int i = cache_ ? 3 : 2; i < kSaveds; ++i) free.emplace_back(SLJIT_S(i), true);
    for (int i = 3; i < kScratches; ++i) free.emplace_back(SLJIT_R(i), false);
    for (size_t k = 0; k < free.size(); ++k) {
      int best = -1;
      for (int s = 0; s < kSlots; ++s)
        if (host_[s] < 0 && uses[s] >= 2 && (best < 0 || uses[s] > uses[best])) best = s;
      if (best < 0) break;
      host_[best] = free[k].first;
      saved_[best] = free[k].second;
    }
  }
  bool held(int s) const { return host_[s] >= 0; }
  static uint32_t bit(int s) { return 1u << s; }
  void ensure(State &st, int s) {
    if (!(st.loaded & bit(s))) {
      sljit_emit_op1(C, SLJIT_MOV32, REG(host_[s]), M(slot_off_[s]));
      st.loaded |= bit(s);
    }
  }
  // A readable operand for the slot: its host register (loaded now if need be) or its place in memory.
  Opnd src(State &st, int s) {
    if (!held(s)) return {SLJIT_MEM1(CPU), slot_off_[s]};
    ensure(st, s);
    return {host_[s], 0};
  }
  // A register holding the slot's value, not to be written: its host register, or `tmp` loaded from memory.
  sljit_s32 rd(State &st, int s, sljit_s32 tmp) {
    if (held(s)) {
      ensure(st, s);
      return host_[s];
    }
    sljit_emit_op1(C, SLJIT_MOV32, REG(tmp), M(slot_off_[s]));
    return tmp;
  }
  // The slot's value copied into the temporary `reg`.
  void ldr(State &st, sljit_s32 reg, int s) {
    const Opnd o = src(st, s);
    sljit_emit_op1(C, SLJIT_MOV32, REG(reg), o.r, o.w);
  }
  // The slot set from a register or an immediate.
  void set(State &st, int s, sljit_s32 r, sljit_sw w) {
    if (held(s)) {
      if (r != host_[s] || w != 0) sljit_emit_op1(C, SLJIT_MOV32, REG(host_[s]), r, w);
      st.loaded |= bit(s);
      st.dirty |= bit(s);
    } else {
      sljit_emit_op1(C, SLJIT_MOV32, M(slot_off_[s]), r, w);
    }
  }
  void str(State &st, int s, sljit_s32 reg) { set(st, s, REG(reg)); }
  // slot = slot <op> b.
  void rmw(State &st, sljit_s32 op, int s, sljit_s32 r, sljit_sw w) {
    if (held(s)) {
      ensure(st, s);
      sljit_emit_op2(C, op, REG(host_[s]), REG(host_[s]), r, w);
      st.dirty |= bit(s);
    } else {
      sljit_emit_op2(C, op, M(slot_off_[s]), M(slot_off_[s]), r, w);
    }
  }
  // Memory gets every slot the state has dirty (the state itself unchanged: for exits and out-of-line paths).
  void write_back(const State &st, bool scratch_only = false) {
    for (int s = 0; s < kSlots; ++s)
      if (held(s) && (st.dirty & bit(s)) && (!scratch_only || !saved_[s]))
        sljit_emit_op1(C, SLJIT_MOV32, M(slot_off_[s]), REG(host_[s]));
  }
  void flush(State &st) {
    write_back(st);
    st.dirty = 0;
  }
  // Around a call on an out-of-line path: scratch registers do not survive it.
  void spill(const State &st) { write_back(st, true); }
  void reload(const State &st) {
    for (int s = 0; s < kSlots; ++s)
      if (held(s) && !saved_[s] && (st.loaded & bit(s))) sljit_emit_op1(C, SLJIT_MOV32, REG(host_[s]), M(slot_off_[s]));
  }

  // ---- small things ----

  void ldm(sljit_s32 reg, sljit_sw off) { sljit_emit_op1(C, SLJIT_MOV32, REG(reg), M(off)); }
  void stm(sljit_sw off, sljit_s32 reg) { sljit_emit_op1(C, SLJIT_MOV32, M(off), REG(reg)); }
  void stmi(sljit_sw off, uint32_t v) { sljit_emit_op1(C, SLJIT_MOV32, M(off), IMM(v)); }
  void op2(sljit_s32 op, sljit_s32 d, sljit_s32 a, sljit_s32 b) { sljit_emit_op2(C, op, REG(d), REG(a), REG(b)); }
  void op2i(sljit_s32 op, sljit_s32 d, sljit_s32 a, uint32_t v) { sljit_emit_op2(C, op, REG(d), REG(a), IMM(v)); }
  sljit_label *label() { return sljit_emit_label(C); }
  void jump_to(sljit_label *l) { sljit_set_label(sljit_emit_jump(C, SLJIT_JUMP), l); }
  void defer(std::function<void()> f) { deferred_.push_back(std::move(f)); }
  void call(void *fn, sljit_s32 types) {
    sljit_emit_icall(C, SLJIT_CALL, types, IMMW(reinterpret_cast<sljit_sw>(fn)));
  }
  void arg_ctx() { sljit_emit_op1(C, SLJIT_MOV_P, REG(R0), IMMW(reinterpret_cast<sljit_sw>(ctx_))); }

  // ---- SR's T bit ----

  // Before an operation whose flags give T: SR's other bits ready in a register (its host one or R2).
  sljit_s32 t_pre(State &st) {
    if (held(kSR)) {
      ensure(st, kSR);
      op2i(SLJIT_AND32, host_[kSR], host_[kSR], ~SH_T);
      st.dirty |= bit(kSR);
      return host_[kSR];
    }
    ldm(R2, slot_off_[kSR]);
    op2i(SLJIT_AND32, R2, R2, ~SH_T);
    return R2;
  }
  void t_post(sljit_s32 sr, sljit_s32 cond) {
    sljit_emit_op_flags(C, SLJIT_OR32, REG(sr), cond);
    if (sr == R2) stm(slot_off_[kSR], R2);
  }
  // T = (a <cond> b), 32-bit.
  void t_cmp(State &st, sljit_s32 cond, sljit_s32 a, sljit_sw aw, sljit_s32 b, sljit_sw bw) {
    const sljit_s32 sr = t_pre(st);
    const sljit_s32 set = (cond == SLJIT_EQUAL || cond == SLJIT_NOT_EQUAL) ? SLJIT_SET_Z : SLJIT_SET(cond & ~1);
    sljit_emit_op2u(C, SLJIT_SUB32 | set, a, aw, b, bw);
    t_post(sr, cond);
  }
  // SR = (SR & ~mask) | bits, `bits` in a register; `tmp` (another temporary) when SR is in memory.
  void sr_merge(State &st, uint32_t mask, sljit_s32 bits, sljit_s32 tmp) {
    if (held(kSR)) {
      ensure(st, kSR);
      op2i(SLJIT_AND32, host_[kSR], host_[kSR], ~mask);
      op2(SLJIT_OR32, host_[kSR], host_[kSR], bits);
      st.dirty |= bit(kSR);
      return;
    }
    ldm(tmp, slot_off_[kSR]);
    op2i(SLJIT_AND32, tmp, tmp, ~mask);
    op2(SLJIT_OR32, tmp, tmp, bits);
    stm(slot_off_[kSR], tmp);
  }
  // T = bit 0 of `reg` (the rest is masked off).
  void t_from_bit(State &st, sljit_s32 reg, sljit_s32 tmp) {
    op2i(SLJIT_AND32, reg, reg, 1);
    sr_merge(st, SH_T, reg, tmp);
  }
  // The T bit, 0 or 1, into `reg`.
  void load_t(State &st, sljit_s32 reg) {
    const Opnd o = src(st, kSR);
    sljit_emit_op2(C, SLJIT_AND32, REG(reg), o.r, o.w, IMM(SH_T));
  }

  // ---- the PC ----

  void load_pc(sljit_s32 reg, const Pc &pc) {
    if (pc.known)
      sljit_emit_op1(C, SLJIT_MOV32, REG(reg), IMM(pc.value));
    else
      ldm(reg, o_pc_);
  }
  void store_pc(const Pc &pc, State &st) {
    if (!pc.known) return;  // a register branch's delay slot: s_.pc in memory already holds the target
    if (st.pc_mem == pc.value) return;
    stmi(o_pc_, pc.value);
    st.pc_mem = pc.value;
  }
  // On an out-of-line path, whose stores the main path does not see.
  void store_pc_here(const Pc &pc) {
    if (pc.known) stmi(o_pc_, pc.value);
  }

  // ---- memory ----

  // The interpreter's accessors for what the machine code does not reach itself: the CPU's state as a device may
  // look at it (icount, the PC; the registers it holds stay where they are), the call, icount again.
  void slow_call(const State &st, const Pc &pc, void *fn, sljit_s32 types) {
    spill(st);
    store_pc_here(pc);
    stm(o_icount_, IC);
    arg_ctx();
    call(fn, types);
    ldm(IC, o_icount_);
    reload(st);
  }

  // Sh7709sCache::access_penalty for a cacheable data access to plain RAM at the address in R1 (below 0xE0000000):
  // the hit on the line used last inline, anything else a call. arg0_ takes the address first (drc_access).
  void data_penalty(State &st, bool write) {
    stm(o_arg0_, R1);
    if (!env_.inline_cache) {
      spill(st);
      arg_ctx();
      sljit_emit_op1(C, SLJIT_MOV32, REG(R2), IMM(write ? 1 : 0));
      // R1 holds the address already.
      call(reinterpret_cast<void *>(h_penalty), SLJIT_ARGS3(32, P, 32, 32));
      op2(SLJIT_SUB32, IC, IC, R0);
      reload(st);
      ldm(R1, o_arg0_);  // the address (arg0_ holds it, as drc_access leaves it)
      return;
    }
    std::vector<sljit_jump *> miss;
    sljit_emit_op2(C, SLJIT_LSHR32, REG(R0), REG(R1), IMM(29));
    miss.push_back(sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R0), IMM(5)));  // P2: not cacheable
    hit_check(R1, write, miss, false, 0, true);
    sljit_label *done = label();
    const State snap = st;
    defer([this, miss, done, snap, write] {
      sljit_label *l = label();
      for (sljit_jump *j : miss) sljit_set_label(j, l);
      spill(snap);
      arg_ctx();
      ldm(R1, o_arg0_);
      sljit_emit_op1(C, SLJIT_MOV32, REG(R2), IMM(write ? 1 : 0));
      call(reinterpret_cast<void *>(h_penalty), SLJIT_ARGS3(32, P, 32, 32));
      op2(SLJIT_SUB32, IC, IC, R0);
      reload(snap);
      ldm(R1, o_arg0_);
      jump_to(done);
    });
  }
  // The cache model's first way holding the line of the address in `addr` (or of `fixed`), when it is the line used
  // last, or a hit on another line (the LRU bytes moved on out of line); a miss jumps to `miss`. Uses R0, R2 and R1
  // (put back from arg0_ when `reload_addr`).
  void hit_check(sljit_s32 addr, bool write, std::vector<sljit_jump *> &miss, bool constant, uint32_t fixed,
                 bool reload_addr) {
    uint32_t line = 0;
    if (constant) {
      line = (fixed & SH34_AM) / 16;
      sljit_emit_op1(C, SLJIT_MOV_P, REG(R0),
                     IMMW(reinterpret_cast<sljit_sw>(cache_model_ + (line % CacheLayout::kBlocks) * 32)));
      sljit_emit_op1(C, SLJIT_MOV32, REG(R2), IMM(line));
    } else {
      sljit_emit_op2(C, SLJIT_AND32, REG(R2), REG(addr), IMM(SH34_AM));
      sljit_emit_op2(C, SLJIT_LSHR32, REG(R2), REG(R2), IMM(4));
      sljit_emit_op2(C, SLJIT_AND, REG(R0), REG(R2), IMMW(CacheLayout::kBlocks - 1));
      sljit_emit_op2(C, SLJIT_SHL, REG(R0), REG(R0), IMMW(5));
      sljit_emit_op2(C, SLJIT_ADD, REG(R0), REG(R0), IMMW(reinterpret_cast<sljit_sw>(cache_model_)));
    }
    sljit_jump *found[CacheLayout::kWays];
    for (uint32_t w = 0; w < CacheLayout::kWays; ++w)
      found[w] = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, SLJIT_MEM1(R0), static_cast<sljit_sw>(8 * w + CacheLayout::kTag),
                                REG(R2));
    miss.push_back(sljit_emit_jump(C, SLJIT_JUMP));
    std::vector<sljit_jump *> done, older;
    for (uint32_t w = 0; w < CacheLayout::kWays; ++w) {
      sljit_set_label(found[w], label());
      if (write) sljit_emit_op1(C, SLJIT_MOV_U8, SLJIT_MEM1(R0), static_cast<sljit_sw>(8 * w + CacheLayout::kDirty), IMM(1));
      sljit_emit_op1(C, SLJIT_MOV_U8, REG(R2), SLJIT_MEM1(R0), static_cast<sljit_sw>(8 * w + CacheLayout::kLru));
      older.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R2), IMM(CacheLayout::kWays - 1)));
      if (w + 1 < CacheLayout::kWays) done.push_back(sljit_emit_jump(C, SLJIT_JUMP));
    }
    sljit_label *l = label();
    for (sljit_jump *j : done) sljit_set_label(j, l);
    // A hit on a line not used last (cache_access): the dirty bit is set above; every way used after it moves back
    // one and it becomes the line used last; the access costs nothing (access_penalty_full returns 0 on a hit, before
    // it changes anything else). The way's own LRU byte is set to kWays first so that the walk brings it to kWays - 1.
    // R2 holds the way's LRU byte; R1 is used, and the address put back from arg0_ for a data access.
    defer([this, older, l, reload_addr] {
      sljit_jump *to_walk[CacheLayout::kWays];
      for (uint32_t w = 0; w < CacheLayout::kWays; ++w) {
        sljit_set_label(older[w], label());
        sljit_emit_op1(C, SLJIT_MOV_U8, SLJIT_MEM1(R0), static_cast<sljit_sw>(8 * w + CacheLayout::kLru),
                       IMM(CacheLayout::kWays));
        to_walk[w] = w + 1 < CacheLayout::kWays ? sljit_emit_jump(C, SLJIT_JUMP) : nullptr;
      }
      sljit_label *walk = label();
      for (sljit_jump *j : to_walk)
        if (j) sljit_set_label(j, walk);
      for (uint32_t j = 0; j < CacheLayout::kWays; ++j) {
        const auto at = static_cast<sljit_sw>(8 * j + CacheLayout::kLru);
        sljit_emit_op1(C, SLJIT_MOV_U8, REG(R1), SLJIT_MEM1(R0), at);
        sljit_jump *keep = sljit_emit_cmp(C, SLJIT_LESS_EQUAL | SLJIT_32, REG(R1), REG(R2));
        op2i(SLJIT_SUB32, R1, R1, 1);
        sljit_emit_op1(C, SLJIT_MOV_U8, SLJIT_MEM1(R0), at, REG(R1));
        sljit_set_label(keep, label());
      }
      if (reload_addr) ldm(R1, o_arg0_);
      jump_to(l);
    });
  }

  // The fast path's test that the address in R1 is plain RAM for an access of `size` bytes (aligned, not the
  // speedup's 8 bytes for a read); jumps out to `slow` otherwise. R0 is used.
  void ram_test(int size, bool write, std::vector<sljit_jump *> &slow) {
    const Sh3Bus::Direct &d = env_.direct;
    const uint32_t mask = (SH34_AM & ~(d.ram_size - 1)) | static_cast<uint32_t>(size - 1);
    sljit_emit_op2(C, SLJIT_AND32, REG(R0), REG(R1), IMM(mask));
    slow.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(d.ram_base)));
    slow.push_back(sljit_emit_cmp(C, SLJIT_GREATER_EQUAL | SLJIT_32, REG(R1), IMM(0xe0000000u)));
    if (!write && d.hooked - d.ram_base < d.ram_size) {
      sljit_emit_op2(C, SLJIT_AND32, REG(R0), REG(R1), IMM((d.ram_size - 1) & ~7u));
      slow.push_back(sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R0), IMM(d.hooked - d.ram_base)));
    }
  }

  // Reads: address in R1 (s_.ea already set where the body sets it), value in R0 (sign-extended for bytes and words).
  // `np`: an access the cache timing charges nothing for.
  void read(State &st, int size, const Pc &pc, bool np = false) {
    void *fn = size == 1 ? reinterpret_cast<void *>(h_rd8)
               : size == 2 ? (np ? reinterpret_cast<void *>(h_rd16_np) : reinterpret_cast<void *>(h_rd16))
                           : (np ? reinterpret_cast<void *>(h_rd32_np) : reinterpret_cast<void *>(h_rd32));
    std::vector<sljit_jump *> slow;
    if (ram_ok_) {
      ram_test(size, false, slow);
      if (cache_ && !np) data_penalty(st, false);
      sljit_emit_op2(C, SLJIT_AND, REG(R0), REG(R1), IMMW(env_.direct.ram_size - 1));
      const sljit_sw base = reinterpret_cast<sljit_sw>(env_.direct.ram);
      if (size == 1) {
        sljit_emit_op1(C, SLJIT_MOV32_S8, REG(R0), SLJIT_MEM1(R0), base);
      } else if (size == 2) {
        sljit_emit_op1(C, SLJIT_MOV32_U16, REG(R0), SLJIT_MEM1(R0), base);
        sljit_emit_op1(C, SLJIT_REV32_S16, REG(R0), REG(R0));
      } else {
        sljit_emit_op1(C, SLJIT_MOV32, REG(R0), SLJIT_MEM1(R0), base);
        sljit_emit_op1(C, SLJIT_REV32, REG(R0), REG(R0));
      }
    } else {
      slow.push_back(sljit_emit_jump(C, SLJIT_JUMP));
    }
    sljit_label *join = label();
    const State snap = st;
    defer([this, slow, join, snap, pc, fn, size] {
      sljit_label *l = label();
      for (sljit_jump *j : slow) sljit_set_label(j, l);
      slow_call(snap, pc, fn, SLJIT_ARGS2(32, P, 32));
      if (size == 1) sljit_emit_op1(C, SLJIT_MOV32_S8, REG(R0), REG(R0));
      if (size == 2) sljit_emit_op1(C, SLJIT_MOV32_S16, REG(R0), REG(R0));
      jump_to(join);
    });
    st.irq_maybe = true;
    st.icache_mru = false;
    impure_ = true;
  }

  // A read at an address known when translating (MOV.W/MOV.L @(disp,PC)), which the cache timing charges nothing for.
  void read_constant(State &st, int size, uint32_t a, const Pc &pc) {
    const Sh3Bus::Direct &d = env_.direct;
    const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
    const uint8_t *host = nullptr;
    uint32_t v = 0;
    if (d.ram && (a & (size - 1)) == 0 && ((pa & ~7u) != d.hooked) && direct_ok(d, pa, size)) {
      const uint32_t off = pa - d.ram_base;
      if (off < d.ram_size) host = d.ram + off;
      else host = d.rom + (pa & d.rom_mask);
    }
    (void)v;
    if (host) {
      if (size == 2) {
        sljit_emit_op1(C, SLJIT_MOV32_U16, REG(R0), ABS(host));
        sljit_emit_op1(C, SLJIT_REV32_S16, REG(R0), REG(R0));
      } else {
        sljit_emit_op1(C, SLJIT_MOV32, REG(R0), ABS(host));
        sljit_emit_op1(C, SLJIT_REV32, REG(R0), REG(R0));
      }
      return;
    }
    sljit_emit_op1(C, SLJIT_MOV32, REG(R1), IMM(a));
    std::vector<sljit_jump *> slow{sljit_emit_jump(C, SLJIT_JUMP)};
    sljit_label *join = label();
    const State snap = st;
    void *fn = size == 2 ? reinterpret_cast<void *>(h_rd16_np) : reinterpret_cast<void *>(h_rd32_np);
    defer([this, slow, join, snap, pc, fn, size] {
      sljit_label *l = label();
      for (sljit_jump *j : slow) sljit_set_label(j, l);
      slow_call(snap, pc, fn, SLJIT_ARGS2(32, P, 32));
      if (size == 2) sljit_emit_op1(C, SLJIT_MOV32_S16, REG(R0), REG(R0));
      jump_to(join);
    });
    st.irq_maybe = true;
    st.icache_mru = false;
    impure_ = true;
  }
  static bool direct_ok(const Sh3Bus::Direct &d, uint32_t pa, int size) {
    uint32_t v = 0;
    switch (size) {
      case 2: return direct_read<2>(d, pa, v);
      default: return direct_read<4>(d, pa, v);
    }
  }

  // Writes: address in R1 (s_.ea already set where the body sets it), data in R2 (both used up).
  void write(State &st, int size, const Pc &pc) {
    void *fn = size == 1 ? reinterpret_cast<void *>(h_wr8)
               : size == 2 ? reinterpret_cast<void *>(h_wr16)
                           : reinterpret_cast<void *>(h_wr32);
    std::vector<sljit_jump *> slow;
    if (ram_ok_) {
      ram_test(size, true, slow);
      const Sh3Bus::Direct &d = env_.direct;
      sljit_emit_op2(C, SLJIT_AND, REG(R0), REG(R1), IMMW(d.ram_size - 1));
      const sljit_sw base = reinterpret_cast<sljit_sw>(d.ram);
      if (size == 1) {
        sljit_emit_op1(C, SLJIT_MOV_U8, SLJIT_MEM1(R0), base, REG(R2));
      } else if (size == 2) {
        sljit_emit_op1(C, SLJIT_REV32_U16, REG(R2), REG(R2));
        sljit_emit_op1(C, SLJIT_MOV_U16, SLJIT_MEM1(R0), base, REG(R2));
      } else {
        sljit_emit_op1(C, SLJIT_REV32, REG(R2), REG(R2));
        sljit_emit_op1(C, SLJIT_MOV32, SLJIT_MEM1(R0), base, REG(R2));
      }
      // The page's written flag (Sh3Bus::Direct::ram_written); an aligned access stays in one page.
      sljit_emit_op2(C, SLJIT_LSHR, REG(R2), REG(R0), IMMW(Sh3Bus::kRamPageShift));
      sljit_emit_op1(C, SLJIT_MOV_U8, SLJIT_MEM1(R2), reinterpret_cast<sljit_sw>(d.ram_written), IMM(1));
      // Code there: the engine marks the blocks the write covers.
      sljit_emit_op2(C, SLJIT_LSHR, REG(R0), REG(R0), IMMW(kCodeRegionShift));
      sljit_emit_op1(C, SLJIT_MOV_U8, REG(R0), SLJIT_MEM1(R0), reinterpret_cast<sljit_sw>(env_.code_map));
      sljit_jump *code = sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(0));
      sljit_label *code_join = label();
      {
        const State snap = st;
        defer([this, code, code_join, snap, size] {
          sljit_set_label(code, label());
          spill(snap);
          sljit_emit_op1(C, SLJIT_MOV32, ABS(&ctx_->addr), REG(R1));
          arg_ctx();
          sljit_emit_op1(C, SLJIT_MOV32, REG(R2), IMM(size));
          call(reinterpret_cast<void *>(h_code_write), SLJIT_ARGS3V(P, 32, 32));
          reload(snap);
          sljit_emit_op1(C, SLJIT_MOV32, REG(R1), ABS(&ctx_->addr));
          jump_to(code_join);
        });
      }
      if (cache_) data_penalty(st, true);
    } else {
      slow.push_back(sljit_emit_jump(C, SLJIT_JUMP));
    }
    sljit_label *join = label();
    const State snap = st;
    defer([this, slow, join, snap, pc, fn] {
      sljit_label *l = label();
      for (sljit_jump *j : slow) sljit_set_label(j, l);
      slow_call(snap, pc, fn, SLJIT_ARGS3V(P, 32, 32));
      jump_to(join);
    });
    st.irq_maybe = true;
    st.icache_mru = false;
    impure_ = true;
    if (block_.writable) st.written_maybe = true;
  }

  // An instruction handed to the interpreter: every register it may read or write in memory, the call, and nothing
  // held after it.
  void interp(State &st, uint16_t op, const Pc &pc) {
    flush(st);
    store_pc(pc, st);
    stm(o_icount_, IC);
    arg_ctx();
    sljit_emit_op1(C, SLJIT_MOV32, REG(R1), IMM(op));
    call(reinterpret_cast<void *>(h_interp), SLJIT_ARGS2V(P, 32));
    ldm(IC, o_icount_);
    st.loaded = 0;
    st.irq_maybe = true;
    st.icache_mru = false;
    impure_ = true;
    if (block_.writable && may_write(op)) st.written_maybe = true;
  }

  // ---- exits ----

  Stub &stub(const State &st, uint32_t executed, Exit exit, Pc pc) {
    stubs_.push_back(Stub{});
    Stub &s = stubs_.back();
    s.executed = executed;
    s.exit = exit;
    s.pc = pc;
    s.st = st;
    return s;
  }
  void emit_exit(const Stub &s) {
    if (s.write_back) write_back(s.st);
    stm(o_icount_, IC);
    if (cache_) {
      if (s.st.pend_dyn) {
        if (s.st.pend_k) op2i(SLJIT_ADD32, PEND, PEND, s.st.pend_k);
        stm(o_pending_, PEND);
      } else {
        stmi(o_pending_, s.st.pend_k);
      }
      sljit_emit_op1(C, SLJIT_MOV32, ABS(&ctx_->at), IMM(s.st.at));
    }
    if (s.pc.known) stmi(o_pc_, s.pc.value);
    if (s.delay == 1) stmi(o_delay_, s.delay_value);
    if (s.exit == kExitSlice) {
      // run_until_cache: drc_pc_ = s_.pc, then return.
      if (s.pc.known) {
        stmi(o_drc_pc_, s.pc.value);
      } else {
        ldm(R0, o_pc_);
        stm(o_drc_pc_, R0);
      }
    }
    sljit_emit_op1(C, SLJIT_MOV32, ABS(&ctx_->executed), IMM(s.executed));
    sljit_emit_op1(C, SLJIT_MOV32, ABS(&ctx_->exit), IMM(s.exit));
    sljit_emit_return_void(C);
  }
  void exit_now(const State &st, uint32_t executed, Exit exit, Pc pc) {
    Stub s;
    s.executed = executed;
    s.exit = exit;
    s.pc = pc;
    s.st = st;
    emit_exit(s);
  }

  // The end of the block where the next block can follow at once: every register in memory, then the jump through
  // the link cell (or Engine::link when the cell does not hold the target), else the exit `exit`.
  void link(State &st, uint32_t executed, Exit exit, Pc target, LinkKind kind) {
    const bool self = target.known && target.value == insns_[0].pc;
    if (looping_ && self && kind == self_cell_->kind && st.at == self_cell_->at &&
        (st.loaded & loop_slots_) == loop_slots_) {
      back_edge(st, executed, exit, target);
      return;
    }
    flush(st);
    if (target.known) store_pc(target, st);
    if (block_.link_count >= Block::kMaxLinks) {
      exit_now(st, executed, exit, target);
      return;
    }
    Link *cell = &block_.links[block_.link_count++];
    if (self && !looping_ && !self_cell_) self_cell_ = cell;
    cell->kind = kind;
    cell->dynamic = !target.known;
    cell->pc = target.known ? target.value : 0;
    cell->at = st.at;
    std::vector<sljit_jump *> fallback, helper;
    // The proof bounds a chain.
    fallback.push_back(sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, ABS(&ctx_->budget), IMM(0)));
    if (!target.known) {
      ldm(R0, o_pc_);
      helper.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), ABS(&cell->pc)));
    }
    sljit_emit_op1(C, SLJIT_MOV, REG(R1), ABS(&cell->gen));
    helper.push_back(
        sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R1), ABS(kind == kLinkJump ? &ctx_->gen : &ctx_->gen_table)));
    sljit_emit_op1(C, SLJIT_MOV_P, REG(R1), ABS(&cell->valid));
    sljit_emit_op1(C, SLJIT_MOV, REG(R1), SLJIT_MEM1(R1), 0);
    helper.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R1), ABS(&ctx_->epoch)));
    sljit_emit_op1(C, SLJIT_MOV_P, REG(R1), ABS(&cell->to));
    sljit_emit_op1(C, SLJIT_MOV_P, ABS(&ctx_->block), REG(R1));
    enter_next(st, executed);
    sljit_emit_ijump(C, SLJIT_JUMP, ABS(&cell->body));
    // A target found by its PC alone: the engine's jump cache, read here as Engine::link reads it first.
    if (env_.jumps && (kind == kLinkJump || (!target.known && !cache_))) {
      sljit_label *jc = label();
      for (sljit_jump *j : helper) sljit_set_label(j, jc);
      helper.clear();
      if (target.known)
        sljit_emit_op1(C, SLJIT_MOV32, REG(R0), IMM(target.value));
      else
        ldm(R0, o_pc_);
      sljit_emit_op2(C, SLJIT_LSHR32, REG(R1), REG(R0), IMM(1));
      sljit_emit_op2(C, SLJIT_AND, REG(R1), REG(R1), IMMW(kJumpEntries - 1));
      sljit_emit_op2(C, SLJIT_SHL, REG(R1), REG(R1), IMMW(6));  // sizeof(JumpEntry)
      sljit_emit_op2(C, SLJIT_ADD, REG(R1), REG(R1), IMMW(reinterpret_cast<sljit_sw>(env_.jumps)));
      helper.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), SLJIT_MEM1(R1),
                                      static_cast<sljit_sw>(offsetof(JumpEntry, pc))));
      sljit_emit_op1(C, SLJIT_MOV, REG(R2), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, gen)));
      helper.push_back(
          sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R2), ABS(kind == kLinkJump ? &ctx_->gen : &ctx_->gen_table)));
      sljit_emit_op1(C, SLJIT_MOV_P, REG(R2), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, valid)));
      sljit_emit_op1(C, SLJIT_MOV, REG(R2), SLJIT_MEM1(R2), 0);
      helper.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R2), ABS(&ctx_->epoch)));
      // Found: the cell filled from it (Engine::fill), so the next pass takes the cell's fast path.
      sljit_emit_op1(C, SLJIT_MOV_P, REG(R2), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, block)));
      sljit_emit_op1(C, SLJIT_MOV_P, ABS(&ctx_->block), REG(R2));
      sljit_emit_op1(C, SLJIT_MOV_P, ABS(&cell->to), REG(R2));
      sljit_emit_op1(C, SLJIT_MOV_P, REG(R2), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, valid)));
      sljit_emit_op1(C, SLJIT_MOV_P, ABS(&cell->valid), REG(R2));
      sljit_emit_op1(C, SLJIT_MOV, REG(R2), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, gen)));
      sljit_emit_op1(C, SLJIT_MOV, ABS(&cell->gen), REG(R2));
      if (!target.known) {
        sljit_emit_op1(C, SLJIT_MOV32, REG(R2), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, pc)));
        sljit_emit_op1(C, SLJIT_MOV32, ABS(&cell->pc), REG(R2));
      }
      sljit_emit_op1(C, SLJIT_MOV_P, REG(R0), SLJIT_MEM1(R1), static_cast<sljit_sw>(offsetof(JumpEntry, body)));
      sljit_emit_op1(C, SLJIT_MOV_P, ABS(&cell->body), REG(R0));
      sljit_emit_op2(C, SLJIT_ADD, ABS(&ctx_->jump_hits), ABS(&ctx_->jump_hits), IMMW(1));
      enter_next(st, executed);
      sljit_emit_ijump(C, SLJIT_JUMP, REG(R0));
    }
    // Engine::link: the target looked up (and the cell filled), or the exit.
    sljit_label *l = label();
    for (sljit_jump *j : helper) sljit_set_label(j, l);
    stm(o_icount_, IC);
    arg_ctx();
    sljit_emit_op1(C, SLJIT_MOV_P, REG(R1), IMMW(reinterpret_cast<sljit_sw>(cell)));
    if (target.known)
      sljit_emit_op1(C, SLJIT_MOV32, REG(R2), IMM(target.value));
    else
      ldm(R2, o_pc_);
    call(reinterpret_cast<void *>(h_link), SLJIT_ARGS3(P, P, P, 32));
    fallback.push_back(sljit_emit_cmp(C, SLJIT_EQUAL, REG(R0), IMMW(0)));
    enter_next(st, executed);
    sljit_emit_ijump(C, SLJIT_JUMP, REG(R0));
    sljit_label *f = label();
    for (sljit_jump *j : fallback) sljit_set_label(j, f);
    exit_now(st, executed, exit, target);
  }
  // What a link does on its way: the counts, the budget, and the gathered cycles where the next block expects them.
  // Leaves R0 alone.
  void enter_next(const State &st, uint32_t executed) {
    // One off the budget for each link (the engine counts the links from it).
    sljit_emit_op2(C, SLJIT_SUB32, ABS(&ctx_->budget), ABS(&ctx_->budget), IMM(1));
    sljit_emit_op2(C, SLJIT_ADD, ABS(&ctx_->linked), ABS(&ctx_->linked), IMMW(executed));
    if (cache_) {
      if (st.pend_dyn) {
        if (st.pend_k) op2i(SLJIT_ADD32, PEND, PEND, st.pend_k);
      } else {
        sljit_emit_op1(C, SLJIT_MOV32, REG(PEND), IMM(st.pend_k));
      }
    }
  }

  // ---- a block that loops in place ----
  //
  // A small block whose branch goes back to its own start, and which reaches nothing outside the CPU (no access but
  // the cache model's, no instruction handed over), is emitted a second time as a loop: its registers stay in host
  // registers from one pass to the next, and its link to itself is a jump back. A link to itself does what the
  // cell's fast path does (the budget, the counts, the gathered cycles) without the cell's checks, which the entry
  // makes once: whether the cell holds this very block for the context's generation and epoch. Nothing the loop runs
  // can change those (no call it makes reaches the engine, the code model, a device or RAM), so the answer holds on
  // every pass; any other exit leaves as the first copy does.

  bool loops_to_itself() const {
    if (insns_.size() > kLoopMax) return false;
    for (const Insn &in : insns_) {
      uint32_t target = 0;
      if (in.cls == kCond || in.cls == kCondDelayed)
        target = in.pc + 4 + static_cast<uint32_t>(static_cast<int8_t>(in.op & 0xff)) * 2;
      else if (in.cls == kDelayed && in.op >> 12 == 10)
        target = in.pc + 4 + static_cast<uint32_t>((static_cast<int32_t>(static_cast<uint32_t>(in.op & 0xfff) << 20) >> 20) * 2);
      else
        continue;
      if (target == insns_[0].pc) return true;
    }
    return false;
  }
  // The entry's check (failing, the first copy at `plain`), every held register loaded, the second copy. Returns
  // where the entry starts.
  sljit_label *emit_loop(sljit_label *plain) {
    sljit_label *entry = label();
    const Link *cell = self_cell_;
    sljit_emit_op1(C, SLJIT_MOV_P, REG(R1), ABS(&cell->to));
    sljit_set_label(sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R1), IMMW(reinterpret_cast<sljit_sw>(&block_))), plain);
    sljit_emit_op1(C, SLJIT_MOV, REG(R1), ABS(&cell->gen));
    sljit_set_label(
        sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R1), ABS(cell->kind == kLinkJump ? &ctx_->gen : &ctx_->gen_table)), plain);
    sljit_emit_op1(C, SLJIT_MOV_P, REG(R1), ABS(&cell->valid));
    sljit_emit_op1(C, SLJIT_MOV, REG(R1), SLJIT_MEM1(R1), 0);
    sljit_set_label(sljit_emit_cmp(C, SLJIT_NOT_EQUAL, REG(R1), ABS(&ctx_->epoch)), plain);
    State st;
    st.pc_mem = insns_[0].pc;
    st.at = block_.at;
    for (int s = 0; s < kSlots; ++s)
      if (held(s)) {
        ensure(st, s);
        loop_slots_ |= bit(s);
      }
    // Every held register counts as changed: the head is also reached from the end of a pass.
    st.dirty = loop_slots_;
    looping_ = true;
    loop_head_ = label();
    run(st);
    looping_ = false;
    return entry;
  }
  // The link to itself: the head's state is the entry's (registers loaded and counted as changed, s_.pc the block's
  // start, the gathered cycles in PEND).
  void back_edge(State &st, uint32_t executed, Exit exit, const Pc &target) {
    sljit_jump *spent = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, ABS(&ctx_->budget), IMM(0));
    store_pc(target, st);
    enter_next(st, executed);
    jump_to(loop_head_);
    sljit_set_label(spent, label());
    exit_now(st, executed, exit, target);
  }

  // ---- the walk over the block ----

  void run(State &st) {
    for (size_t i = 0; i < insns_.size(); ++i) {
      const Insn &in = insns_[i];
      const Pc here{true, in.pc};
      check_written(st, i, here);
      const Pc next{true, in.pc + 2};
      switch (in.cls) {
        case kOp: {
          one(st, in, next);
          const auto executed = static_cast<uint32_t>(i + 1);
          if (!cache_) {
            end_interp(st, executed, next);
            if (i + 1 == insns_.size()) {
              link(st, executed, kExitNext, next, kLinkNext);
              return;
            }
          } else {
            act_access(st, in.op, executed, next);
            if (!sequence(st, executed, next, i + 1 < insns_.size() ? &insns_[i + 1] : nullptr)) {
              emitted_ = i + 1;  // a head to check after a write: the block ends there
              return;
            }
            if (i + 1 == insns_.size()) {
              link(st, executed, kExitNext, next, kLinkNext);
              return;
            }
          }
          break;
        }
        case kCond: emit_cond(st, i); return;
        case kDelayed: emit_delayed(st, i); return;
        case kCondDelayed: emit_cond_delayed(st, i); return;
        default: return;
      }
    }
  }

  // A write before this instruction may have changed the block's code: leave, so the interpreter fetches it.
  void check_written(State &st, size_t i, const Pc &here) {
    if (i == 0 || !st.written_maybe) return;
    stub(st, static_cast<uint32_t>(i), kExitNext, here)
        .jumps.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, ABS(&ctx_->code_written), IMM(0)));
    st.written_maybe = false;
  }

  // Interpreter timing, after an instruction outside a delay slot whose cycles are taken off: the slice ends when
  // icount is not above zero (the engine takes a pending interrupt there), else run_until takes a pending interrupt
  // here (the call leaves when it did).
  void end_interp(State &st, uint32_t executed, const Pc &next) {
    stub(st, executed, kExitNext, next)
        .jumps.push_back(sljit_emit_cmp(C, SLJIT_SIG_LESS_EQUAL | SLJIT_32, REG(IC), IMM(0)));
    irq_check(st, executed, next);
  }
  void irq_check(State &st, uint32_t executed, const Pc &next) {
    if (!st.irq_maybe) return;
    sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R0), M(o_test_irq_));
    sljit_jump *set = sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(0));
    sljit_label *back = label();
    st.irq_maybe = false;
    const State snap = st;
    defer([this, set, back, snap, executed, next] {
      sljit_set_label(set, label());
      write_back(snap);
      store_pc_here(next);
      stm(o_icount_, IC);
      arg_ctx();
      call(reinterpret_cast<void *>(h_irq), SLJIT_ARGS1(32, P));
      reload(snap);
      Stub &s = stub(snap, executed, kExitIrq, Pc{false, 0});
      s.write_back = false;
      s.jumps.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(0)));
      jump_to(back);
    });
  }

  // Cache timing, generate_update_cycles: the gathered cycles off icount; the slice ends if it went below zero.
  void take(State &st, uint32_t executed, const Pc &next) {
    sljit_jump *j;
    if (st.pend_dyn && st.pend_k) {
      op2(SLJIT_SUB32, IC, IC, PEND);
      sljit_emit_op2(C, SLJIT_SUB32 | SLJIT_SET_SIG_LESS, REG(IC), REG(IC), IMM(st.pend_k));
      j = sljit_emit_jump(C, SLJIT_SIG_LESS);
    } else if (st.pend_dyn) {
      sljit_emit_op2(C, SLJIT_SUB32 | SLJIT_SET_SIG_LESS, REG(IC), REG(IC), REG(PEND));
      j = sljit_emit_jump(C, SLJIT_SIG_LESS);
    } else if (st.pend_k) {
      sljit_emit_op2(C, SLJIT_SUB32 | SLJIT_SET_SIG_LESS, REG(IC), REG(IC), IMM(st.pend_k));
      j = sljit_emit_jump(C, SLJIT_SIG_LESS);
    } else {
      j = sljit_emit_cmp(C, SLJIT_SIG_LESS | SLJIT_32, REG(IC), IMM(0));
    }
    st.pend_dyn = false;
    st.pend_k = 0;
    stub(st, executed, kExitSlice, next).jumps.push_back(j);
  }
  void act_access(State &st, uint16_t op, uint32_t executed, const Pc &next) {
    if (drc_op(op).kind == kDrcAccess) take(st, executed, next);
  }

  // Cache timing, the end of a pass outside a delay slot (the walk worked out when translating): the next entry of the
  // sequence, or the sequence's end (its cycles taken off, then the next sequence of the code model's block if it
  // starts here, else the jump through the hash table). False when the block ends here.
  bool sequence(State &st, uint32_t executed, const Pc &next, const Insn *following) {
    const ShDrcCode &code = A::code(cpu_);
    // A write since the last check may have changed the head's opcode: then it is checked as the loop checks it.
    const Walk w = walk_after(code, st.at, next.value, st.written_maybe ? nullptr : following);
    if (w.end) {
      if (st.pend_k) {
        take(st, executed, next);
      } else if (st.pend_dyn) {
        sljit_jump *none = sljit_emit_cmp(C, SLJIT_SIG_LESS_EQUAL | SLJIT_32, REG(PEND), IMM(0));
        take(st, executed, next);
        sljit_set_label(none, label());
      }
      st.pend_dyn = false;
      st.pend_k = 0;
    }
    switch (w.kind) {
      case Walk::kContinue: st.at = w.at; return true;
      case Walk::kJump: link(st, executed, kExitJump, next, kLinkJump); return false;
      default:
        st.at = w.at;
        link(st, executed, kExitValidate, next, kLinkValidate);
        return false;
    }
  }

  // The cache timing's work before an instruction's body (Stepper::step_cache).
  void prelude(State &st, const Insn &in) {
    if (!cache_) return;
    for (uint32_t f : flushes_)
      if (f == in.pc) {
        stmi(o_drc_pc_, in.pc);
        st.drc_known = true;
        st.drc_value = in.pc;
        st.icache_mru = false;
        break;
      }
    st.pend_k += drc_op(in.op).cycles;
    const uint32_t group = in.op >> 12u;
    if (group == 0 || group == 4 || group == 15) icache(st);
  }
  // cfunc_drc_update_icache: the write-back or precharge in progress moves on a cycle, then the access penalty of
  // drc_pc_ (inline for the common cases: no write-back in progress; a hit on the line used last).
  void icache(State &st) {
    if (!env_.inline_cache) {
      spill(st);
      arg_ctx();
      call(reinterpret_cast<void *>(h_icache), SLJIT_ARGS1(32, P));
      op2(SLJIT_SUB32, IC, IC, R0);
      reload(st);
      return;
    }
    std::vector<sljit_jump *> full, miss;
    sljit_emit_op1(C, SLJIT_MOV32, REG(R0), ABS(cache_model_ + CacheLayout::kWbActive));
    full.push_back(sljit_emit_cmp(C, SLJIT_NOT_EQUAL | SLJIT_32, REG(R0), IMM(0)));
    sljit_emit_op1(C, SLJIT_MOV32, REG(R0), ABS(cache_model_ + CacheLayout::kPrecharge));
    sljit_jump *none = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R0), IMM(0));
    op2i(SLJIT_SUB32, R0, R0, 1);
    sljit_emit_op1(C, SLJIT_MOV32, ABS(cache_model_ + CacheLayout::kPrecharge), REG(R0));
    sljit_set_label(none, label());
    // Since the last update nothing touched the model and drc_pc_ is the same: a cacheable line is still the one used
    // last in its first way, so the access is a hit that changes nothing (a read) and costs nothing; only an address
    // the cache does not hold (P2, P4) still needs the call.
    const bool same = st.icache_mru;
    if (st.drc_known) {
      const uint32_t region = st.drc_value >> 29;
      if (region == 5 || region == 7)
        miss.push_back(sljit_emit_jump(C, SLJIT_JUMP));
      else if (!same)
        hit_check(R1, false, miss, true, st.drc_value, false);
      st.icache_mru = region != 5 && region != 7;
    } else {
      // Is_cacheable: the top three bits 5 or 7 are the uncached regions, those with bits 31 and 29 set.
      ldm(R1, o_drc_pc_);
      sljit_emit_op2(C, SLJIT_OR32, REG(R0), REG(R1), IMM(0x40000000u));
      miss.push_back(sljit_emit_cmp(C, SLJIT_GREATER_EQUAL | SLJIT_32, REG(R0), IMM(0xe0000000u)));
      if (!same) hit_check(R1, false, miss, false, 0, false);
      st.icache_mru = true;
    }
    sljit_label *done = label();
    const State snap = st;
    defer([this, full, miss, done, snap] {
      sljit_set_label(full[0], label());
      spill(snap);
      arg_ctx();
      call(reinterpret_cast<void *>(h_icache), SLJIT_ARGS1(32, P));
      sljit_jump *j = sljit_emit_jump(C, SLJIT_JUMP);
      sljit_label *l = label();
      for (sljit_jump *m : miss) sljit_set_label(m, l);
      spill(snap);
      arg_ctx();
      call(reinterpret_cast<void *>(h_icache_penalty), SLJIT_ARGS1(32, P));
      sljit_set_label(j, label());
      op2(SLJIT_SUB32, IC, IC, R0);
      reload(snap);
      jump_to(done);
    });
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
  void one(State &st, const Insn &in, const Pc &pc) {
    prelude(st, in);
    int extra = 0;
    bool cfunc = cache_ && drc_op(in.op).arg0;
    if (cfunc && plain_cfunc(in.op)) {
      stmi(o_arg0_, in.op);  // what the cache timing's loop stores before such a body
      cfunc = false;
    }
    if (cfunc || !body(st, in.op, pc, extra)) {
      interp(st, in.op, pc);
      extra = 0;  // the body took its own extra cycles off icount
      handed_[static_cast<size_t>(&in - insns_.data())] = 1;
    }
    if (!cache_) op2i(SLJIT_SUB32, IC, IC, static_cast<uint32_t>(1 + extra));
  }

  // BT, BF.
  void emit_cond(State &st, size_t i) {
    const Insn &in = insns_[i];
    const bool bt = ((in.op >> 8) & 15) == 9;
    const uint32_t target = in.pc + 4 + static_cast<uint32_t>(static_cast<int8_t>(in.op & 0xff)) * 2;
    prelude(st, in);
    load_t(st, R0);
    sljit_jump *not_taken = sljit_emit_cmp(C, (bt ? SLJIT_EQUAL : SLJIT_NOT_EQUAL) | SLJIT_32, REG(R0), IMM(0));
    const auto executed = static_cast<uint32_t>(i + 1);
    const Pc to{true, target}, next{true, in.pc + 2};
    {
      State taken = st;
      stmi(o_ea_, target);  // s_.pc = s_.ea = target
      if (!cache_) {
        op2i(SLJIT_SUB32, IC, IC, 3);
        end_interp(taken, executed, to);
        link(taken, executed, kExitNext, to, kLinkNext);
      } else {
        take(taken, executed, to);
        link(taken, executed, kExitJump, to, kLinkJump);
      }
    }
    sljit_set_label(not_taken, label());
    if (!cache_) {
      op2i(SLJIT_SUB32, IC, IC, 1);
      end_interp(st, executed, next);
      link(st, executed, kExitNext, next, kLinkNext);
    } else {
      st.pend_dyn = false;  // the path not taken loses the gathered cycles
      st.pend_k = 0;
      if (sequence(st, executed, next, nullptr)) link(st, executed, kExitNext, next, kLinkNext);
    }
  }

  // BRA, BSR, BRAF, BSRF, JMP, JSR, RTS: the branch, then its delay slot, then the block ends.
  void emit_delayed(State &st, size_t i) {
    const Insn &in = insns_[i];
    prelude(st, in);
    const uint32_t lo6 = in.op & 0x3f, n = (in.op >> 8) & 15;
    const uint32_t group = in.op >> 12u;
    int extra = 1;
    Pc target{false, 0};
    if (group == 10 || group == 11) {
      // BRA, BSR: s_.delay = s_.ea = s_.pc + sext12(d) * 2 + 2
      const int32_t disp = static_cast<int32_t>(static_cast<uint32_t>(in.op & 0xfff) << 20) >> 20;
      target = Pc{true, in.pc + 4 + static_cast<uint32_t>(disp * 2)};
      if (group == 11) set(st, kPR, IMM(in.pc + 4));
      stmi(o_ea_, target.value);
    } else if (group == 0 && (in.op & 0xff) == 0x23) {  // BRAF: s_.delay = s_.pc + s_.r[m] + 2
      ldr(st, R0, static_cast<int>(n));
      op2i(SLJIT_ADD32, R0, R0, in.pc + 4);
      stm(o_delay_, R0);
    } else if (group == 0 && (in.op & 0xff) == 0x03) {  // BSRF
      ldr(st, R0, static_cast<int>(n));
      set(st, kPR, IMM(in.pc + 4));
      op2i(SLJIT_ADD32, R0, R0, in.pc + 4);
      stm(o_delay_, R0);
    } else if (group == 0) {  // RTS: s_.delay = s_.ea = s_.pr
      ldr(st, R0, kPR);
      stm(o_ea_, R0);
      stm(o_delay_, R0);
    } else {  // JSR (0x0b), JMP (0x2b): s_.delay = s_.ea = s_.r[m]
      ldr(st, R0, static_cast<int>(n));
      if (lo6 == 0x0b) {
        set(st, kPR, IMM(in.pc + 4));
      } else {
        extra = 0;  // MAME charges JMP nothing extra
      }
      stm(o_ea_, R0);
      stm(o_delay_, R0);
    }
    slot(st, i, target, extra);
  }

  // BT/S, BF/S: taken, as BRA with the slot after; not taken, the slot is the next instruction like any other.
  void emit_cond_delayed(State &st, size_t i) {
    const Insn &in = insns_[i];
    const bool bt = ((in.op >> 8) & 15) == 13;
    const uint32_t target = in.pc + 4 + static_cast<uint32_t>(static_cast<int8_t>(in.op & 0xff)) * 2;
    prelude(st, in);
    load_t(st, R0);
    sljit_jump *not_taken = sljit_emit_cmp(C, (bt ? SLJIT_EQUAL : SLJIT_NOT_EQUAL) | SLJIT_32, REG(R0), IMM(0));
    {
      State taken = st;
      stmi(o_ea_, target);  // s_.delay = s_.ea = target
      slot(taken, i, Pc{true, target}, 1);
    }
    sljit_set_label(not_taken, label());
    const auto executed = static_cast<uint32_t>(i + 1);
    const Pc next{true, in.pc + 2};
    const Insn &s = insns_[i + 1];
    if (!cache_) {
      op2i(SLJIT_SUB32, IC, IC, 1);
      end_interp(st, executed, next);
    } else {
      st.pend_dyn = false;  // lost, as for BT and BF
      st.pend_k = 0;
      if (!sequence(st, executed, next, &s)) return;
    }
    // The slot as an ordinary instruction.
    check_written(st, i + 1, next);
    const Pc after{true, s.pc + 2};
    one(st, s, after);
    if (!cache_) {
      end_interp(st, executed + 1, after);
      link(st, executed + 1, kExitNext, after, kLinkNext);
    } else {
      act_access(st, s.op, executed + 1, after);
      if (sequence(st, executed + 1, after, nullptr)) link(st, executed + 1, kExitNext, after, kLinkNext);
    }
  }

  // A taken delayed branch's slot (insns_[i + 1]), with s_.delay set to the target (`target`, or in memory).
  void slot(State &st, size_t i, const Pc &target, int extra) {
    const Insn &in = insns_[i];
    const auto executed = static_cast<uint32_t>(i + 1);
    if (!cache_) {
      // run_until can stop between a branch and its slot: s_.pc at the slot, s_.delay the target.
      sljit_emit_op2(C, SLJIT_SUB32 | SLJIT_SET_SIG_LESS_EQUAL, REG(IC), REG(IC), IMM(1 + extra));
      Stub &s = stub(st, executed, kExitNext, Pc{true, in.pc + 2});
      if (target.known) {
        s.delay = 1;
        s.delay_value = target.value;
      } else {
        s.delay = 2;
      }
      s.jumps.push_back(sljit_emit_jump(C, SLJIT_SIG_LESS_EQUAL));
    }
    // The slot runs with s_.pc = s_.delay, s_.delay = 0 (a constant target is stored by the slot's first call, if
    // any, or by the exit).
    if (!target.known) {
      ldm(R0, o_delay_);
      stm(o_pc_, R0);
      stmi(o_delay_, 0);
      st.pc_mem = kPcDynamic;
    }
    // No exit between a branch and its slot: the branch writes no memory, and the check before it saw every write.
    const Insn &s = insns_[i + 1];
    one(st, s, target);
    if (!cache_) {
      end_interp(st, executed + 1, target);
      link(st, executed + 1, kExitNext, target, kLinkNext);
    } else {
      take(st, executed + 1, target);
      link(st, executed + 1, kExitJump, target, kLinkJump);
    }
  }

  // ---- instruction bodies (Sh3's, by name); false when the instruction is handed to the interpreter ----

  void cmp_rr(State &st, uint32_t m, uint32_t n, sljit_s32 cond) {
    const sljit_s32 a = rd(st, static_cast<int>(n), R0);
    const sljit_s32 b = rd(st, static_cast<int>(m), R1);
    t_cmp(st, cond, REG(a), REG(b));
  }
  // R1 = slot + disp; s_.ea = R1.
  void ea_disp(State &st, int s, uint32_t disp) {
    const Opnd o = src(st, s);
    sljit_emit_op2(C, SLJIT_ADD32, REG(R1), o.r, o.w, IMM(disp));
    stm(o_ea_, R1);
  }
  // R1 = slot + R0; s_.ea = R1.
  void ea_r0(State &st, int s) {
    ldr(st, R1, s);
    const sljit_s32 b = rd(st, 0, R0);
    op2(SLJIT_ADD32, R1, R1, b);
    stm(o_ea_, R1);
  }

  bool body(State &st, uint16_t op, const Pc &pc, int &extra) {
    const int n = (op >> 8) & 15, m = (op >> 4) & 15;
    const uint32_t i8 = op & 0xff;
    switch (op >> 12) {
      case 0: return group0(st, op, pc, extra);
      case 1:  // MOVLS4: ea = Rn + d*4; write_long(ea, Rm)
        ea_disp(st, n, (op & 15) * 4);
        ldr(st, R2, m);
        write(st, 4, pc);
        return true;
      case 2: return group2(st, op, pc);
      case 3: return group3(st, op, extra);
      case 4: return group4(st, op, pc, extra);
      case 5:  // MOVLL4: ea = Rm + d*4; Rn = read_long(ea)
        ea_disp(st, m, (op & 15) * 4);
        read(st, 4, pc);
        str(st, n, R0);
        return true;
      case 6: return group6(st, op, pc);
      case 7:  // ADDI
        rmw(st, SLJIT_ADD32, n, IMM(static_cast<int8_t>(i8)));
        return true;
      case 8: return group8(st, op, pc);
      case 9:  // MOVWI: ea = pc + d*2 + 2; Rn = sext16(read_word(ea))
        if (pc.known) {
          const uint32_t a = pc.value + i8 * 2 + 2;
          stmi(o_ea_, a);
          read_constant(st, 2, a, pc);
        } else {
          load_pc(R1, pc);
          op2i(SLJIT_ADD32, R1, R1, i8 * 2 + 2);
          stm(o_ea_, R1);
          read(st, 2, pc, true);
        }
        str(st, n, R0);
        return true;
      case 12: return group12(st, op, pc, extra);
      case 13:  // MOVLI: ea = ((pc + 2) & ~3) + d*4; Rn = read_long(ea)
        if (pc.known) {
          const uint32_t a = ((pc.value + 2) & ~3u) + i8 * 4;
          stmi(o_ea_, a);
          read_constant(st, 4, a, pc);
        } else {
          load_pc(R1, pc);
          op2i(SLJIT_ADD32, R1, R1, 2);
          op2i(SLJIT_AND32, R1, R1, ~3u);
          op2i(SLJIT_ADD32, R1, R1, i8 * 4);
          stm(o_ea_, R1);
          read(st, 4, pc, true);
        }
        str(st, n, R0);
        return true;
      case 14:  // MOVI
        set(st, n, IMM(static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(i8)))));
        return true;
      default: return false;  // 15: floating point, which the SH7709S does not have (report_unimplemented)
    }
  }

  void mov_from_mem(State &st, int n, sljit_sw off) {
    ldm(R0, off);
    str(st, n, R0);
  }
  void mov_from(State &st, int n, int s) {
    ldr(st, R0, s);
    str(st, n, R0);
  }

  // execute_one_0000 and execute_one_0000_common.
  bool group0(State &st, uint16_t op, const Pc &pc, int &extra) {
    const int n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 0xff) {
      case 0x52: case 0x62: case 0x43: case 0x63: case 0xe3: case 0x68: case 0xe8: case 0x4a: case 0xca:
      case 0x93: case 0xa3: case 0xb3:
        return true;  // nothing
      case 0x32: mov_from_mem(st, n, o_ssr_); return true;
      case 0x42: mov_from_mem(st, n, o_spc_); return true;
      case 0x3a: case 0xba: mov_from_mem(st, n, o_sgr_); return true;
      case 0x7a: case 0xfa: mov_from_mem(st, n, o_dbr_); return true;
      case 0x82: case 0x92: case 0xa2: case 0xb2: case 0xc2: case 0xd2: case 0xe2: case 0xf2:  // STC Rm_BANK
      case 0x83:                                                                              // PREF
      case 0xc3:                                                                              // MOVCA.L
      case 0x38: case 0xb8: case 0x48: case 0xc8: case 0x58: case 0xd8:                       // LDTLB CLRS SETS
      case 0x5a: case 0xda: case 0x6a: case 0xea:                                             // FPUL, FPSCR
        return false;
      default: break;
    }
    switch (op & 0x3f) {
      case 0x02: mov_from(st, n, kSR); return true;
      case 0x04: case 0x14: case 0x24: case 0x34:  // MOVBS0: ea = Rn + R0; write_byte(ea, Rm)
      case 0x05: case 0x15: case 0x25: case 0x35:
      case 0x06: case 0x16: case 0x26: case 0x36: {
        const int size = (op & 3) == 0 ? 1 : (op & 3) == 1 ? 2 : 4;
        ea_r0(st, n);
        ldr(st, R2, m);
        write(st, size, pc);
        return true;
      }
      case 0x07: case 0x17: case 0x27: case 0x37: {  // MULL
        ldr(st, R0, n);
        const sljit_s32 b = rd(st, m, R1);
        op2(SLJIT_MUL32, R0, R0, b);
        str(st, kMACL, R0);
        extra = 1;
        return true;
      }
      case 0x08: rmw(st, SLJIT_AND32, kSR, IMM(~SH_T)); return true;  // CLRT
      case 0x09: return true;                                         // NOP
      case 0x0a: mov_from(st, n, kMACH); return true;
      case 0x0c: case 0x1c: case 0x2c: case 0x3c:  // MOVBL0: ea = Rm + R0; Rn = sext8(read_byte(ea))
      case 0x0d: case 0x1d: case 0x2d: case 0x3d:
      case 0x0e: case 0x1e: case 0x2e: case 0x3e: {
        const int size = (op & 3) == 0 ? 1 : (op & 3) == 1 ? 2 : 4;
        ea_r0(st, m);
        read(st, size, pc);
        str(st, n, R0);
        return true;
      }
      case 0x12: mov_from(st, n, kGBR); return true;
      case 0x18: rmw(st, SLJIT_OR32, kSR, IMM(SH_T)); return true;                      // SETT
      case 0x19: rmw(st, SLJIT_AND32, kSR, IMM(~(SH_M | SH_Q | SH_T))); return true;   // DIV0U
      case 0x1a: mov_from(st, n, kMACL); return true;
      case 0x22: mov_from_mem(st, n, o_vbr_); return true;
      case 0x28:  // CLRMAC
        set(st, kMACH, IMM(0));
        set(st, kMACL, IMM(0));
        return true;
      case 0x29: load_t(st, R0); str(st, n, R0); return true;  // MOVT
      case 0x2a: mov_from(st, n, kPR); return true;
      case 0x0f: case 0x1f: case 0x2f: case 0x3f: return false;  // MAC.L
      default: return true;  // ILLEGAL: nothing
    }
  }

  // op0010.
  bool group2(State &st, uint16_t op, const Pc &pc) {
    const int n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 15) {
      case 0: case 1: case 2: {  // MOVBS: ea = Rn; write_byte(ea, Rm)
        const int size = (op & 15) == 0 ? 1 : (op & 15) == 1 ? 2 : 4;
        ldr(st, R1, n);
        stm(o_ea_, R1);
        ldr(st, R2, m);
        write(st, size, pc);
        return true;
      }
      case 3: return true;
      case 4: case 5: case 6: {  // MOVBM: data = Rm; Rn -= 1; write_byte(Rn, data)
        const uint32_t size = (op & 15) == 4 ? 1 : (op & 15) == 5 ? 2 : 4;
        ldr(st, R2, m);
        rmw(st, SLJIT_SUB32, n, IMM(size));
        ldr(st, R1, n);
        write(st, static_cast<int>(size), pc);
        return true;
      }
      case 7: {  // DIV0S: Q = Rn>>31, M = Rm>>31, T = (Rm ^ Rn)>>31
        ldr(st, R0, n);
        ldr(st, R1, m);
        op2(SLJIT_XOR32, R2, R0, R1);
        op2i(SLJIT_LSHR32, R2, R2, 31);
        op2i(SLJIT_LSHR32, R0, R0, 31);
        op2i(SLJIT_SHL32, R0, R0, 8);
        op2(SLJIT_OR32, R2, R2, R0);
        op2i(SLJIT_LSHR32, R1, R1, 31);
        op2i(SLJIT_SHL32, R1, R1, 9);
        op2(SLJIT_OR32, R2, R2, R1);
        sr_merge(st, SH_Q | SH_M | SH_T, R2, R0);
        return true;
      }
      case 8: {  // TST: T = (Rn & Rm) == 0
        const sljit_s32 a = rd(st, n, R0);
        const sljit_s32 b = rd(st, m, R1);
        const sljit_s32 sr = t_pre(st);
        sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(a), REG(b));
        t_post(sr, SLJIT_ZERO);
        return true;
      }
      case 9: case 10: case 11: {  // AND, XOR, OR
        const sljit_s32 o = (op & 15) == 9 ? SLJIT_AND32 : (op & 15) == 10 ? SLJIT_XOR32 : SLJIT_OR32;
        const sljit_s32 b = rd(st, m, R0);
        rmw(st, o, n, REG(b));
        return true;
      }
      case 12: {  // CMPSTR: T = some byte of Rn ^ Rm is zero
        const sljit_s32 a = rd(st, n, R0);
        const sljit_s32 b = rd(st, m, R1);
        op2(SLJIT_XOR32, R0, a, b);
        const sljit_s32 sr = t_pre(st);
        for (uint32_t mask : {0xff000000u, 0x00ff0000u, 0x0000ff00u, 0x000000ffu}) {
          sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R0), IMM(mask));
          sljit_emit_op_flags(C, SLJIT_OR32, REG(sr), SLJIT_ZERO);
        }
        if (sr == R2) stm(slot_off_[kSR], R2);
        return true;
      }
      case 13:  // XTRCT: Rn = (Rn >> 16) | (Rm << 16)
        ldr(st, R0, n);
        ldr(st, R1, m);
        op2i(SLJIT_LSHR32, R0, R0, 16);
        op2i(SLJIT_SHL32, R1, R1, 16);
        op2(SLJIT_OR32, R0, R0, R1);
        str(st, n, R0);
        return true;
      case 14: case 15:  // MULU, MULS: MACL = (u16/s16)Rn * (u16/s16)Rm
        ldr(st, R0, n);
        ldr(st, R1, m);
        sljit_emit_op1(C, (op & 15) == 14 ? SLJIT_MOV32_U16 : SLJIT_MOV32_S16, REG(R0), REG(R0));
        sljit_emit_op1(C, (op & 15) == 14 ? SLJIT_MOV32_U16 : SLJIT_MOV32_S16, REG(R1), REG(R1));
        op2(SLJIT_MUL32, R0, R0, R1);
        str(st, kMACL, R0);
        return true;
      default: return false;
    }
  }

  // op0011.
  bool group3(State &st, uint16_t op, int &extra) {
    const int n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 15) {
      case 0: cmp_rr(st, m, n, SLJIT_EQUAL); return true;
      case 2: cmp_rr(st, m, n, SLJIT_GREATER_EQUAL); return true;      // CMPHS
      case 3: cmp_rr(st, m, n, SLJIT_SIG_GREATER_EQUAL); return true;  // CMPGE
      case 6: cmp_rr(st, m, n, SLJIT_GREATER); return true;            // CMPHI
      case 7: cmp_rr(st, m, n, SLJIT_SIG_GREATER); return true;        // CMPGT
      case 8: {                                                        // SUB
        const sljit_s32 b = rd(st, m, R0);
        rmw(st, SLJIT_SUB32, n, REG(b));
        return true;
      }
      case 12: {  // ADD
        const sljit_s32 b = rd(st, m, R0);
        rmw(st, SLJIT_ADD32, n, REG(b));
        return true;
      }
      case 5: case 13: {  // DMULU, DMULS: MACH:MACL = Rn * Rm, 64 bits
        const sljit_s32 ext = (op & 15) == 5 ? SLJIT_MOV_U32 : SLJIT_MOV_S32;
        const Opnd a = src(st, n);
        sljit_emit_op1(C, ext, REG(R0), a.r, a.w);
        const Opnd b = src(st, m);
        sljit_emit_op1(C, ext, REG(R1), b.r, b.w);
        op2(SLJIT_MUL, R0, R0, R1);
        str(st, kMACL, R0);
        sljit_emit_op2(C, SLJIT_LSHR, REG(R0), REG(R0), IMMW(32));
        str(st, kMACH, R0);
        extra = 1;
        return true;
      }
      case 10: case 14: {  // SUBC, ADDC: with T as carry in and out
        const bool add = (op & 15) == 14;
        const sljit_s32 o = (add ? SLJIT_ADD32 : SLJIT_SUB32) | SLJIT_SET_CARRY;
        ldr(st, R0, n);
        const sljit_s32 b = rd(st, m, R1);
        sljit_emit_op2(C, o, REG(R0), REG(R0), REG(b));
        sljit_emit_op_flags(C, SLJIT_MOV32, REG(R2), SLJIT_CARRY);
        load_t(st, R1);
        sljit_emit_op2(C, o, REG(R0), REG(R0), REG(R1));
        sljit_emit_op_flags(C, SLJIT_OR32, REG(R2), SLJIT_CARRY);
        str(st, n, R0);
        t_from_bit(st, R2, R1);
        return true;
      }
      case 4: div1(st, m, n); return true;
      case 11: case 15: {  // SUBV, ADDV: T = the signed result overflowed
        const bool add = (op & 15) == 15;
        ldr(st, R0, n);
        const sljit_s32 b = rd(st, m, R1);
        const sljit_s32 sr = t_pre(st);
        sljit_emit_op2(C, (add ? SLJIT_ADD32 : SLJIT_SUB32) | SLJIT_SET_OVERFLOW, REG(R0), REG(R0), REG(b));
        t_post(sr, SLJIT_OVERFLOW);
        str(st, n, R0);
        return true;
      }
      default: return false;  // 1 and 9 are illegal (never reach here)
    }
  }

  // DIV1. Q' = Q (Rn's old top bit) ^ carry ^ M, where the step subtracts Rm when the old Q equals M (carry: the
  // borrow) and adds it otherwise (carry: the carry); T = (Q' == M). Sh3::DIV1's four cases, folded. Rn is worked on
  // where it lives (its host register or memory); SR in its host register or R2.
  void div1(State &st, int m, int n) {
    sljit_s32 sr = R2;
    if (held(kSR)) {
      ensure(st, kSR);
      sr = host_[kSR];
      st.dirty |= bit(kSR);
    } else {
      ldm(R2, slot_off_[kSR]);
    }
    const Opnd rn = src(st, n);
    sljit_emit_op2(C, SLJIT_LSHR32, REG(R0), rn.r, rn.w, IMM(31));  // Q from Rn's top bit
    op2i(SLJIT_AND32, R1, sr, SH_T);
    rmw(st, SLJIT_SHL32, n, IMM(1));
    rmw(st, SLJIT_OR32, n, REG(R1));  // Rn = Rn << 1 | T
    const Opnd rm = src(st, m);       // Rm as it is now: Rn itself (already shifted) when m == n
    op2i(SLJIT_AND32, R1, sr, SH_Q | SH_M);
    sljit_jump *sub0 = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R1), IMM(0));
    sljit_jump *sub1 = sljit_emit_cmp(C, SLJIT_EQUAL | SLJIT_32, REG(R1), IMM(SH_Q | SH_M));
    rmw(st, SLJIT_ADD32 | SLJIT_SET_CARRY, n, rm.r, rm.w);
    sljit_emit_op_flags(C, SLJIT_MOV32, REG(R1), SLJIT_CARRY);
    sljit_jump *join = sljit_emit_jump(C, SLJIT_JUMP);
    sljit_label *sub = label();
    sljit_set_label(sub0, sub);
    sljit_set_label(sub1, sub);
    rmw(st, SLJIT_SUB32 | SLJIT_SET_CARRY, n, rm.r, rm.w);
    sljit_emit_op_flags(C, SLJIT_MOV32, REG(R1), SLJIT_CARRY);
    sljit_set_label(join, label());
    op2(SLJIT_XOR32, R0, R0, R1);  // Q ^ carry
    sljit_emit_op2(C, SLJIT_LSHR32, REG(R1), REG(sr), IMM(9));
    op2i(SLJIT_AND32, R1, R1, 1);  // M
    op2(SLJIT_XOR32, R0, R0, R1);  // Q'
    op2(SLJIT_XOR32, R1, R1, R0);
    op2i(SLJIT_XOR32, R1, R1, 1);  // T = !(Q' ^ M)
    op2i(SLJIT_AND32, sr, sr, ~(SH_Q | SH_T));
    op2i(SLJIT_SHL32, R0, R0, 8);
    op2(SLJIT_OR32, sr, sr, R0);
    op2(SLJIT_OR32, sr, sr, R1);
    if (sr == R2) stm(slot_off_[kSR], R2);
  }

  // SHAD, SHLD: Rm >= 0 shifts left by Rm & 31; otherwise right by 32 - (Rm & 31) (all of it when that is 32),
  // done as a shift by ~Rm & 31 and one more.
  void shift_dynamic(State &st, int m, int n, bool arithmetic) {
    ldr(st, R0, n);
    ldr(st, R1, m);
    sljit_jump *right = sljit_emit_cmp(C, SLJIT_SIG_LESS | SLJIT_32, REG(R1), IMM(0));
    op2i(SLJIT_AND32, R1, R1, 31);
    op2(SLJIT_SHL32, R0, R0, R1);
    sljit_jump *join = sljit_emit_jump(C, SLJIT_JUMP);
    sljit_set_label(right, label());
    op2i(SLJIT_XOR32, R1, R1, ~0u);
    op2i(SLJIT_AND32, R1, R1, 31);
    const sljit_s32 sh = arithmetic ? SLJIT_ASHR32 : SLJIT_LSHR32;
    op2(sh, R0, R0, R1);
    op2i(sh, R0, R0, 1);
    sljit_set_label(join, label());
    str(st, n, R0);
  }

  // execute_one_4000 and execute_one_4000_common.
  bool group4(State &st, uint16_t op, const Pc &pc, int &extra) {
    const int n = (op >> 8) & 15;
    const uint32_t lo8 = op & 0xff;
    switch (lo8) {
      case 0x42: case 0x46: case 0x4a: case 0x53: case 0x57: case 0x5e: case 0x63: case 0x67: case 0x6e:
      case 0x82: case 0x86: case 0x8a: case 0x92: case 0x96: case 0x9a: case 0xa2: case 0xa6: case 0xaa:
      case 0xc2: case 0xc6: case 0xca: case 0xd2: case 0xd6: case 0xda: case 0xe2: case 0xe6: case 0xea:
        return true;  // ILLEGAL: nothing
      case 0x3e: ldr(st, R0, n); stm(o_ssr_, R0); return true;  // LDC Rn,SSR
      case 0x4e: ldr(st, R0, n); stm(o_spc_, R0); return true;  // LDC Rn,SPC
      default: break;
    }
    if ((lo8 & 15) == 0x0c || (lo8 & 15) == 0x0d) {  // SHAD, SHLD
      shift_dynamic(st, (op >> 4) & 15, n, (lo8 & 15) == 0x0c);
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
      case 0x00: case 0x20: shift_t(st, n, true, SLJIT_SHL32); return true;   // SHLL, SHAL
      case 0x01: shift_t(st, n, false, SLJIT_LSHR32); return true;            // SHLR
      case 0x21: shift_t(st, n, false, SLJIT_ASHR32); return true;            // SHAR
      case 0x04: shift_t(st, n, true, SLJIT_ROTL32); return true;             // ROTL
      case 0x05: shift_t(st, n, false, SLJIT_ROTR32); return true;            // ROTR
      case 0x24: {  // ROTCL: temp = Rn >> 31; Rn = (Rn << 1) | T; T = temp
        ldr(st, R0, n);
        load_t(st, R1);
        op2i(SLJIT_LSHR32, R2, R0, 31);
        op2i(SLJIT_SHL32, R0, R0, 1);
        op2(SLJIT_OR32, R0, R0, R1);
        str(st, n, R0);
        sr_merge(st, SH_T, R2, R1);
        return true;
      }
      case 0x25: {  // ROTCR: temp = T << 31; T = Rn & 1; Rn = (Rn >> 1) | temp
        ldr(st, R0, n);
        load_t(st, R1);
        op2i(SLJIT_SHL32, R1, R1, 31);
        op2i(SLJIT_AND32, R2, R0, 1);
        op2i(SLJIT_LSHR32, R0, R0, 1);
        op2(SLJIT_OR32, R0, R0, R1);
        str(st, n, R0);
        sr_merge(st, SH_T, R2, R1);
        return true;
      }
      case 0x08: rmw(st, SLJIT_SHL32, n, IMM(2)); return true;
      case 0x09: rmw(st, SLJIT_LSHR32, n, IMM(2)); return true;
      case 0x18: rmw(st, SLJIT_SHL32, n, IMM(8)); return true;
      case 0x19: rmw(st, SLJIT_LSHR32, n, IMM(8)); return true;
      case 0x28: rmw(st, SLJIT_SHL32, n, IMM(16)); return true;
      case 0x29: rmw(st, SLJIT_LSHR32, n, IMM(16)); return true;
      case 0x02: push(st, n, kMACH, 0, pc); return true;             // STSMMACH
      case 0x12: push(st, n, kMACL, 0, pc); return true;             // STSMMACL
      case 0x22: push(st, n, kPR, 0, pc); return true;               // STSMPR
      case 0x03: push(st, n, kSR, 0, pc); extra = 1; return true;    // STCMSR
      case 0x13: push(st, n, kGBR, 0, pc); extra = 1; return true;   // STCMGBR
      case 0x23: push(st, n, -1, o_vbr_, pc); extra = 1; return true;  // STCMVBR
      case 0x06: pop(st, n, kMACH, 0, pc); return true;              // LDSMMACH
      case 0x16: pop(st, n, kMACL, 0, pc); return true;              // LDSMMACL
      case 0x26: pop(st, n, kPR, 0, pc); return true;                // LDSMPR
      case 0x17: pop(st, n, kGBR, 0, pc); extra = 2; return true;    // LDCMGBR
      case 0x27: pop(st, n, -1, o_vbr_, pc); extra = 2; return true;   // LDCMVBR
      case 0x0a: mov_from(st, kMACH, n); return true;                // LDSMACH
      case 0x1a: mov_from(st, kMACL, n); return true;                // LDSMACL
      case 0x2a: mov_from(st, kPR, n); return true;                  // LDSPR
      case 0x1e: mov_from(st, kGBR, n); return true;                 // LDCGBR
      case 0x2e: ldr(st, R0, n); stm(o_vbr_, R0); return true;       // LDCVBR
      case 0x10: {                                                   // DT: Rn--; T = Rn == 0
        if (held(n)) ensure(st, n);
        const sljit_s32 sr = t_pre(st);
        rmw(st, SLJIT_SUB32 | SLJIT_SET_Z, n, IMM(1));
        t_post(sr, SLJIT_ZERO);
        return true;
      }
      case 0x11: {  // CMPPZ
        const sljit_s32 a = rd(st, n, R0);
        t_cmp(st, SLJIT_SIG_GREATER_EQUAL, REG(a), IMM(0));
        return true;
      }
      case 0x15: {  // CMPPL
        const sljit_s32 a = rd(st, n, R0);
        t_cmp(st, SLJIT_SIG_GREATER, REG(a), IMM(0));
        return true;
      }
      case 0x1b: {  // TAS: ea = Rn; temp = read_byte(ea); T = temp == 0; write_byte(ea, temp | 0x80)
        ldr(st, R1, n);
        stm(o_ea_, R1);
        read(st, 1, pc);
        sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R0), REG(R0));
        t_cmp(st, SLJIT_EQUAL, REG(R0), IMM(0));
        op2i(SLJIT_OR32, R2, R0, 0x80);
        ldm(R1, o_ea_);
        write(st, 1, pc);
        extra = 3;
        return true;
      }
      case 0x0f: case 0x1f: case 0x2f: case 0x3f: return false;  // MAC.W
      default: return true;  // ILLEGAL: nothing
    }
  }

  // T = the bit shifted out (bit 31 when `left`, else bit 0); Rn = Rn <op> 1.
  void shift_t(State &st, int n, bool left, sljit_s32 o) {
    ldr(st, R0, n);
    if (left)
      op2i(SLJIT_LSHR32, R1, R0, 31);
    else
      op2i(SLJIT_AND32, R1, R0, 1);
    op2i(o, R0, R0, 1);
    str(st, n, R0);
    sr_merge(st, SH_T, R1, R2);
  }
  // STS.L/STC.L x,@-Rn: Rn -= 4; ea = Rn; write_long(ea, x). `from`: a slot, or (-1) the CPU field at `off`.
  void push(State &st, int n, int from, sljit_sw off, const Pc &pc) {
    rmw(st, SLJIT_SUB32, n, IMM(4));
    ldr(st, R1, n);
    stm(o_ea_, R1);
    if (from >= 0)
      ldr(st, R2, from);
    else
      ldm(R2, off);
    write(st, 4, pc);
  }
  // LDS.L/LDC.L @Rn+,x: ea = Rn; x = read_long(ea); Rn += 4
  void pop(State &st, int n, int to, sljit_sw off, const Pc &pc) {
    ldr(st, R1, n);
    stm(o_ea_, R1);
    read(st, 4, pc);
    if (to >= 0)
      str(st, to, R0);
    else
      stm(off, R0);
    rmw(st, SLJIT_ADD32, n, IMM(4));
  }

  // op0110.
  bool group6(State &st, uint16_t op, const Pc &pc) {
    const int n = (op >> 8) & 15, m = (op >> 4) & 15;
    switch (op & 15) {
      case 0: case 1: case 2: {  // MOVBL: ea = Rm; Rn = sext8(read_byte(ea))
        const int size = (op & 15) == 0 ? 1 : (op & 15) == 1 ? 2 : 4;
        ldr(st, R1, m);
        stm(o_ea_, R1);
        read(st, size, pc);
        str(st, n, R0);
        return true;
      }
      case 3: mov_from(st, n, m); return true;
      case 4: case 5: case 6: {  // MOVBP: Rn = sext8(read_byte(Rm)); if (n != m) Rm += 1
        const uint32_t size = (op & 15) == 4 ? 1 : (op & 15) == 5 ? 2 : 4;
        ldr(st, R1, m);
        read(st, static_cast<int>(size), pc);
        str(st, n, R0);
        if (n != m) rmw(st, SLJIT_ADD32, m, IMM(size));
        return true;
      }
      case 7:  // NOT
        ldr(st, R0, m);
        op2i(SLJIT_XOR32, R0, R0, 0xffffffffu);
        str(st, n, R0);
        return true;
      case 8:  // SWAPB: Rn = (Rm & 0xffff0000) | ((Rm & 0xff) << 8) | ((Rm >> 8) & 0xff)
        ldr(st, R0, m);
        op2i(SLJIT_AND32, R1, R0, 0xffff0000u);
        op2i(SLJIT_AND32, R2, R0, 0xff);
        op2i(SLJIT_SHL32, R2, R2, 8);
        op2(SLJIT_OR32, R1, R1, R2);
        op2i(SLJIT_LSHR32, R0, R0, 8);
        op2i(SLJIT_AND32, R0, R0, 0xff);
        op2(SLJIT_OR32, R0, R0, R1);
        str(st, n, R0);
        return true;
      case 9:  // SWAPW
        ldr(st, R0, m);
        op2i(SLJIT_ROTL32, R0, R0, 16);
        str(st, n, R0);
        return true;
      case 10: {  // NEGC: temp = Rm; Rn = 0 - temp - T; T = temp || T
        ldr(st, R0, m);
        load_t(st, R1);
        sljit_emit_op2(C, SLJIT_SUB32, REG(R2), IMM(0), REG(R0));
        op2(SLJIT_SUB32, R2, R2, R1);
        str(st, n, R2);
        op2(SLJIT_OR32, R0, R0, R1);
        t_cmp(st, SLJIT_NOT_EQUAL, REG(R0), IMM(0));
        return true;
      }
      case 11:  // NEG
        ldr(st, R0, m);
        sljit_emit_op2(C, SLJIT_SUB32, REG(R0), IMM(0), REG(R0));
        str(st, n, R0);
        return true;
      case 12: case 13: case 14: case 15: {  // EXTUB, EXTUW, EXTSB, EXTSW
        static constexpr sljit_s32 kOps[] = {SLJIT_MOV32_U8, SLJIT_MOV32_U16, SLJIT_MOV32_S8, SLJIT_MOV32_S16};
        ldr(st, R0, m);
        sljit_emit_op1(C, kOps[(op & 15) - 12], REG(R0), REG(R0));
        str(st, n, R0);
        return true;
      }
      default: return false;
    }
  }

  // op1000 (the branches are emit_cond and emit_cond_delayed's).
  bool group8(State &st, uint16_t op, const Pc &pc) {
    const int m = (op >> 4) & 15;
    const uint32_t d = op & 15;
    switch ((op >> 8) & 15) {
      case 0: case 1: {  // MOVBS4, MOVWS4: ea = Rm + d*size; write(ea, R0)
        const uint32_t size = ((op >> 8) & 15) == 0 ? 1 : 2;
        ea_disp(st, m, d * size);
        ldr(st, R2, 0);
        write(st, static_cast<int>(size), pc);
        return true;
      }
      case 4: case 5: {  // MOVBL4, MOVWL4: ea = Rm + d*size; R0 = sext(read(ea))
        const uint32_t size = ((op >> 8) & 15) == 4 ? 1 : 2;
        ea_disp(st, m, d * size);
        read(st, static_cast<int>(size), pc);
        str(st, 0, R0);
        return true;
      }
      case 8: {  // CMPIM: T = R0 == sext8(i)
        const sljit_s32 a = rd(st, 0, R0);
        t_cmp(st, SLJIT_EQUAL, REG(a), IMM(static_cast<int8_t>(op & 0xff)));
        return true;
      }
      default: return false;
    }
  }

  // op1100 (TRAPA ends a block).
  bool group12(State &st, uint16_t op, const Pc &pc, int &extra) {
    const uint32_t i = op & 0xff;
    const uint32_t sub = (op >> 8) & 15;
    switch (sub) {
      case 0: case 1: case 2: {  // MOVBSG...: ea = GBR + d*size; write(ea, R0)
        const uint32_t size = 1u << sub;
        ea_disp(st, kGBR, i * size);
        ldr(st, R2, 0);
        write(st, static_cast<int>(size), pc);
        return true;
      }
      case 4: case 5: case 6: {  // MOVBLG...: ea = GBR + d*size; R0 = sext(read(ea))
        const uint32_t size = 1u << (sub - 4);
        ea_disp(st, kGBR, i * size);
        read(st, static_cast<int>(size), pc);
        str(st, 0, R0);
        return true;
      }
      case 7:  // MOVA: ea = ((pc + 2) & ~3) + d*4; R0 = ea
        if (pc.known) {
          const uint32_t a = ((pc.value + 2) & ~3u) + i * 4;
          stmi(o_ea_, a);
          set(st, 0, IMM(a));
        } else {
          load_pc(R0, pc);
          op2i(SLJIT_ADD32, R0, R0, 2);
          op2i(SLJIT_AND32, R0, R0, ~3u);
          op2i(SLJIT_ADD32, R0, R0, i * 4);
          stm(o_ea_, R0);
          str(st, 0, R0);
        }
        return true;
      case 8: {  // TSTI: T = (i & R0) == 0
        const sljit_s32 a = rd(st, 0, R0);
        const sljit_s32 sr = t_pre(st);
        sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(a), IMM(i));
        t_post(sr, SLJIT_ZERO);
        return true;
      }
      case 9: rmw(st, SLJIT_AND32, 0, IMM(i)); return true;   // ANDI
      case 10: rmw(st, SLJIT_XOR32, 0, IMM(i)); return true;  // XORI
      case 11:                                                // ORI, with MAME's two extra cycles
        rmw(st, SLJIT_OR32, 0, IMM(i));
        extra = 2;
        return true;
      case 12: case 13: case 14: case 15: {  // TSTM, ANDM, XORM, ORM: ea = GBR + R0
        ea_r0(st, kGBR);
        read(st, 1, pc);
        sljit_emit_op1(C, SLJIT_MOV32_U8, REG(R0), REG(R0));
        if (sub == 12) {  // T = (i & byte) == 0
          const sljit_s32 sr = t_pre(st);
          sljit_emit_op2u(C, SLJIT_AND32 | SLJIT_SET_Z, REG(R0), IMM(i));
          t_post(sr, SLJIT_ZERO);
          extra = 2;
          return true;
        }
        const sljit_s32 o = sub == 13 ? SLJIT_AND32 : sub == 14 ? SLJIT_XOR32 : SLJIT_OR32;
        op2i(o, R2, R0, i);
        ldm(R1, o_ea_);
        write(st, 1, pc);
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
  const TranslatorEnv &env_;
  BlockContext *ctx_;
  const bool cache_;
  bool ram_ok_ = false;
  uint8_t *cache_model_ = nullptr;
  std::vector<uint32_t> flushes_;
  std::vector<Stub> stubs_;
  std::vector<std::function<void()>> deferred_;
  std::vector<uint8_t> handed_;
  sljit_label *body_ = nullptr;
  size_t emitted_ = insns_.size();
  // A block that loops in place: the first copy's link cell to its own start, whether it reaches anything outside the
  // CPU, and while the second copy is emitted, its head and the registers held there.
  static constexpr size_t kLoopMax = 16;
  Link *self_cell_ = nullptr;
  bool impure_ = false;
  bool looping_ = false;
  sljit_label *loop_head_ = nullptr;
  uint32_t loop_slots_ = 0;
  sljit_s32 host_[kSlots];
  bool saved_[kSlots] = {};
  sljit_sw slot_off_[kSlots] = {};
  sljit_sw o_pc_ = 0, o_vbr_ = 0, o_ea_ = 0, o_delay_ = 0, o_ssr_ = 0, o_spc_ = 0, o_sgr_ = 0, o_dbr_ = 0;
  sljit_sw o_icount_ = 0, o_test_irq_ = 0, o_pending_ = 0, o_drc_pc_ = 0, o_arg0_ = 0;
};

#undef M
#undef ABS
#undef IMM
#undef IMMW
#undef REG

}  // namespace

// Whether an instruction can write memory (Sh3's bodies). The SH-3's stores: MOV.B/W/L Rm,@(R0,Rn) and MOVCA.L (0);
// MOV.L Rm,@(disp,Rn) (1); MOV.B/W/L Rm,@Rn and @-Rn (2, and the reserved 2nm3, which the interpreter runs as
// nothing, counted to be safe); STS.L and STC.L to @-Rn (4nm2, 4nm3) and TAS.B (4n1B); MOV.B/W R0,@(disp,Rn) (80, 81);
// MOV.B/W/L R0,@(disp,GBR) (C0-C2) and AND.B, XOR.B, OR.B @(R0,GBR) (CD-CF); and group 15, which the SH7709S does not
// have, counted to be safe. Nothing else writes memory: an exception or interrupt on the SH-3 saves the PC and SR in
// SPC and SSR, not on a stack.
bool may_write(uint16_t op) {
  const uint32_t lo8 = op & 0xff, lo4 = op & 15, sub = (op >> 8) & 15;
  switch (op >> 12) {
    case 0: return (lo4 >= 4 && lo4 <= 6) || lo8 == 0xc3;
    case 1: return true;
    case 2: return lo4 <= 6;
    case 4: return lo4 == 2 || lo4 == 3 || lo8 == 0x1b;
    case 8: return sub <= 1;
    case 12: return sub <= 2 || sub >= 13;
    case 15: return true;
    default: return false;
  }
}

const uint8_t *Cv1kCodeMemory::code(uint32_t phys, bool &writable) const {
  constexpr uint32_t kRamBase = 0x0C000000, kRamSize = 0x800000;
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

std::unique_ptr<Block> Translator::translate(Sh3 &cpu, uint32_t pc, uint32_t at, int limit) {
  auto block = std::make_unique<Block>();
  block->pc = pc;
  block->phys = pc & SH34_AM;
  block->at = at;
  block->cache_timing = A::cache_timing(cpu);
  if (pc >= 0xe0000000 || (pc & 1)) return block;
  const ShDrcCode &model = A::code(cpu);
  if (block->cache_timing && (at >= model.size() || model.desc(at).pc != pc)) return block;

  // The instructions: up to a branch and its slot, an instruction left to the interpreter's loop, the limit, or
  // memory the block cannot read from (another region, or not contiguous with its start).
  std::vector<Insn> insns;
  const uint8_t *host0 = nullptr;
  bool writable0 = false;
  auto fetch = [&](size_t i, uint16_t &op) {
    const uint32_t a = pc + static_cast<uint32_t>(2 * i);
    if (a >= 0xe0000000) return false;
    bool w = false;
    const uint8_t *p = code_.code(a & SH34_AM, w);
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
  // Cache timing: the block ends where the code model's walk leaves the instructions in a row (a jump through the
  // hash table, or a head to check that is not the next instruction).
  if (block->cache_timing) {
    uint32_t a = at;
    for (size_t i = 0; i + 1 < insns.size() && insns[i].cls == kOp; ++i) {
      const Walk w = walk_after(model, a, insns[i].pc + 2, &insns[i + 1]);
      if (w.kind != Walk::kContinue) {
        insns.resize(i + 1);
        break;
      }
      a = w.at;
    }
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
  Emitter e(c, cpu, *block, insns, env_);
  if (!e.emit()) {
    sljit_free_compiler(c);
    block->link_count = 0;
    return block;
  }
  void *code = memory_.generate(c);
  sljit_label *body = e.body();
  if (code) block->body = reinterpret_cast<const void *>(sljit_get_label_addr(body));
  sljit_free_compiler(c);
  if (!code) return nullptr;  // the code memory is full
  block->code = reinterpret_cast<BlockCode>(code);
  block->handed = e.handed();
  if (const size_t n = e.emitted(); n < insns.size()) {
    block->count = static_cast<uint16_t>(n);
    block->bytes = static_cast<uint32_t>(2 * n);
    block->copy.resize(block->bytes);
    block->ops.resize(n);
    block->handed.resize(n);
  }
  int handed = 0;
  for (uint8_t h : block->handed) handed += h;
  block->translated = static_cast<uint16_t>(block->count - handed);
  return block;
}

}  // namespace ibara::recomp
