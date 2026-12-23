#include "block_check.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <vector>

#include "state.h"

namespace ibara::recomp {
namespace {

using A = Sh3Access;

std::string hex(uint64_t v, int digits = 8) {
  char b[24];
  std::snprintf(b, sizeof b, "%0*" PRIX64, digits, v);
  return b;
}

std::string both(const char *name, uint64_t interpreter, uint64_t block, int digits = 8) {
  return std::string(name) + ": interpreter " + hex(interpreter, digits) + ", block " + hex(block, digits);
}

uint64_t now_ns() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

}  // namespace

void CpuSnap::take(Sh3 &c, const Stepper *stepper, bool copy_cache) {
  s = A::s(c);
  cycles = A::cycles(c);
  slice_start = A::slice_start(c);
  running = A::running(c);
  reported_unimplemented = A::reported_unimplemented(c);
  slice_budget = A::slice_budget(c);
  side.take(c);
  pending = A::pending(c);
  drc_pc = A::drc_pc(c);
  arg0 = A::arg0(c);
  slot_update = A::slot_update(c);
  no_penalty = A::no_penalty(c);
  interpreter_body = A::interpreter_body(c);
  has_cache = A::cache_timing(c);
  live = nullptr;
  if (has_cache) {
    if (copy_cache)
      cache = A::cache(c);
    else
      live = &A::cache(c);
  }
  has_at = stepper != nullptr;
  at = stepper ? stepper->at() : 0;
}

void CpuSnap::give(Sh3 &c, Stepper *stepper, bool with_cache) const {
  A::s(c) = s;
  A::cycles(c) = cycles;
  A::slice_start(c) = slice_start;
  A::running(c) = running;
  A::reported_unimplemented(c) = reported_unimplemented;
  A::slice_budget(c) = slice_budget;
  side.give(c);
  A::pending(c) = pending;
  A::drc_pc(c) = drc_pc;
  A::arg0(c) = arg0;
  A::slot_update(c) = slot_update;
  A::no_penalty(c) = no_penalty;
  A::interpreter_body(c) = interpreter_body;
  if (has_cache && with_cache && !live) A::cache(c) = cache;
  if (stepper && has_at) stepper->set_at(at);
}

std::string CpuSnap::differs(const CpuSnap &w) const {
  const auto &a = w.s;  // the interpreter's
  const auto &b = s;    // the block's
  static const char *const kR[16] = {"R0", "R1", "R2",  "R3",  "R4",  "R5",  "R6",  "R7",
                                     "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15"};
  if (a.pc != b.pc) return both("PC", a.pc, b.pc);
  for (int i = 0; i < 16; ++i)
    if (a.r[i] != b.r[i]) return both(kR[i], a.r[i], b.r[i]);
  if (a.sr != b.sr) return both("SR", a.sr, b.sr);
  if (a.pr != b.pr) return both("PR", a.pr, b.pr);
  if (a.gbr != b.gbr) return both("GBR", a.gbr, b.gbr);
  if (a.vbr != b.vbr) return both("VBR", a.vbr, b.vbr);
  if (a.mach != b.mach) return both("MACH", a.mach, b.mach);
  if (a.macl != b.macl) return both("MACL", a.macl, b.macl);
  if (a.ea != b.ea) return both("EA", a.ea, b.ea);
  if (a.delay != b.delay) return both("delay", a.delay, b.delay);
  if (a.ssr != b.ssr) return both("SSR", a.ssr, b.ssr);
  if (a.spc != b.spc) return both("SPC", a.spc, b.spc);
  if (a.sgr != b.sgr) return both("SGR", a.sgr, b.sgr);
  if (a.dbr != b.dbr) return both("DBR", a.dbr, b.dbr);
  for (int k = 0; k < 2; ++k)
    for (int i = 0; i < 8; ++i)
      if (a.rbnk[k][i] != b.rbnk[k][i])
        return both(("R" + std::to_string(i) + "_BANK" + std::to_string(k)).c_str(), a.rbnk[k][i], b.rbnk[k][i]);
  if (a.sleep_mode != b.sleep_mode) return both("sleep_mode", a.sleep_mode, b.sleep_mode, 2);
  if (w.side.icount != side.icount)
    return "icount (the cycle count): interpreter " + std::to_string(w.side.icount) + ", block " +
           std::to_string(side.icount);
  if (w.cycles != cycles) return both("cycles", w.cycles, cycles, 1);
  if (w.slice_start != slice_start || w.slice_budget != slice_budget || w.running != running) return "the slice";
  if (const std::string d = side.differs(w.side); !d.empty()) return d;
  if (w.pending != pending)
    return "pending (cycles gathered): interpreter " + std::to_string(w.pending) + ", block " + std::to_string(pending);
  if (w.drc_pc != drc_pc) return both("drc_pc", w.drc_pc, drc_pc);
  if (w.arg0 != arg0) return both("arg0", w.arg0, arg0);
  if (w.slot_update != slot_update) return both("slot_update", w.slot_update, slot_update, 1);
  if (w.no_penalty != no_penalty || w.interpreter_body != interpreter_body) return "no_penalty/interpreter_body";
  if (w.has_at && has_at && w.at != at) return both("at (the code model's position)", w.at, at, 1);
  const Sh7709sCache &theirs = w.live ? *w.live : w.cache, &mine = live ? *live : cache;
  if (w.has_cache && has_cache && !same_cache(theirs, mine)) {
    std::vector<uint8_t> x, y;
    StateWriter wx(x), wy(y);
    theirs.save(wx);
    mine.save(wy);
    for (size_t i = 0; i < x.size() && i < y.size(); ++i)
      if (x[i] != y[i])
        return "the cache model, byte " + std::to_string(i) + " of its state (a line's 8 bytes from 0, the rest " +
               "from 8192): interpreter " + hex(x[i], 2) + ", block " + hex(y[i], 2);
  }
  if (w.reported_unimplemented != reported_unimplemented) return "reported_unimplemented";
  return {};
}

BlockChecker::BlockChecker(Engine &engine, ProbeBus &bus) : engine_(engine), bus_(bus), cpu_(engine.cpu()) {
  engine.stepper().set_before_compile([this] {
    if (armed_ && !code_before_) code_before_ = A::code(cpu_);
  });
}

BlockChecker::Reference BlockChecker::reference(const Block &block, uint32_t limit) {
  Stepper &st = engine_.stepper();
  const auto &s = A::s(cpu_);
  const bool cache = A::cache_timing(cpu_);
  Reference r;
  while (r.steps < limit) {
    // The instructions the block holds, in order: an interrupt taken, or a branch, ends the run.
    if (s.pc != block.pc + 2 * r.steps) break;
    if (cache) {
      r.slice_end = st.step_cache();
    } else {
      st.step();
      r.slice_end = A::icount(cpu_) <= 0;
    }
    ++r.steps;
    if (r.slice_end) break;
  }
  return r;
}

BlockContext BlockChecker::translated(Block &block, bool &slice_end) {
  BlockContext ctx;
  engine_.run_block(block, ctx);
  slice_end = engine_.finish(ctx);
  return ctx;
}

std::string BlockChecker::compare(Block &block, const CpuSnap &start, const Reference &ref, const CpuSnap &after,
                                  uint32_t &executed) {
  Stepper &st = engine_.stepper();
  std::optional<ShDrcCode> live;
  if (code_before_) {
    live = std::move(A::code(cpu_));
    A::code(cpu_) = *code_before_;
  }
  start.give(cpu_, &st);
  bus_.replay();
  bool block_end = false;
  const BlockContext ctx = translated(block, block_end);
  const size_t block_accesses = bus_.position();
  std::string diff = bus_.difference();
  executed = ctx.executed;
  // Compared where it is unless the interpreter must run again below (which changes the CPU's cache model).
  CpuSnap &got = got_;
  got.take(cpu_, &st, executed < ref.steps);
  if (diff.empty() && executed > ref.steps)
    diff = "the block ran " + std::to_string(executed) + " instructions where the interpreter stopped after " +
           std::to_string(ref.steps);
  if (diff.empty()) {
    const CpuSnap *want = &after;
    size_t want_accesses = ref.accesses;
    bool want_end = ref.slice_end;
    CpuSnap &again = again_;
    if (executed < ref.steps) {
      // The block handed over early: the interpreter's state after as many instructions, on the same recording.
      if (code_before_) A::code(cpu_) = *code_before_;
      start.give(cpu_, &st);
      bus_.replay();
      const Reference r2 = reference(block, executed);
      again.take(cpu_, &st, false);
      want = &again;
      want_accesses = bus_.position();
      want_end = r2.slice_end;
      if (!bus_.difference().empty()) diff = "the interpreter's second run: " + bus_.difference();
    }
    if (diff.empty()) diff = got.differs(*want);
    if (diff.empty() && block_accesses != want_accesses)
      diff = "the block made " + std::to_string(block_accesses) + " bus accesses, the interpreter " +
             std::to_string(want_accesses);
    if (diff.empty() && block_end != want_end)
      diff = std::string("the slice ") + (want_end ? "ends" : "goes on") + " there for the interpreter, " +
             (block_end ? "ends" : "goes on") + " for the block";
  }
  if (live) A::code(cpu_) = std::move(*live);
  return diff;
}

std::string BlockChecker::locate(const Block &block, const CpuSnap &start, uint32_t executed,
                                 const std::string &found) {
  std::string list;
  for (uint32_t i = 0; i < block.count; ++i) {
    const uint32_t op = (uint32_t{block.copy[2 * i]} << 8) | block.copy[2 * i + 1];
    list += (i ? " " : "") + hex(op, 4) + (i < block.handed.size() && block.handed[i] ? "*" : "");
  }
  std::string text = std::string(block.cache_timing ? "cache" : "interpreter") + " timing, block at " +
                     hex(block.pc) + " (" + list + "; * handed to the interpreter), stopped after " +
                     std::to_string(executed) + ": " + found;
  // The first instruction: the shortest block from the same start that differs too. When no shorter one differs, it
  // is among the instructions after the longest that agreed: the last one, or a branch and its delay slot (which no
  // cut separates).
  Stepper &st = engine_.stepper();
  std::optional<ShDrcCode> live;
  if (code_before_) live = A::code(cpu_);
  auto opcode_at = [&](uint32_t i) { return (uint32_t{block.copy[2 * i]} << 8) | block.copy[2 * i + 1]; };
  uint32_t agreed = 0;  // instructions of the longest shorter block found alike
  bool named = false;
  for (int limit = 1; limit < block.count; ++limit) {
    std::unique_ptr<Block> b = engine_.translate_alone(block.pc, limit);
    if (!b || !b->code || b->count >= block.count) continue;
    if (code_before_) A::code(cpu_) = *code_before_;
    start.give(cpu_, &st);
    bus_.replay();
    Reference r = reference(*b, b->count);
    r.accesses = bus_.position();
    CpuSnap a;
    a.take(cpu_, &st);
    uint32_t ex = 0;
    const std::string d = compare(*b, start, r, a, ex);
    if (!d.empty()) {
      const uint32_t at = block.pc + 2 * (b->count - 1);
      text += "\n  first at instruction " + std::to_string(b->count) + " (" + hex(at) + ", opcode " +
              hex(opcode_at(b->count - 1u), 4) + "), the block cut there: " + d;
      named = true;
      break;
    }
    agreed = std::max<uint32_t>(agreed, b->count);
  }
  if (!named && agreed < block.count) {
    // Every shorter block agreed: the difference is in instruction agreed + 1 or (a branch's slot) after it.
    const uint32_t first = agreed + 1, last = block.count;
    text += "\n  first at instruction " + std::to_string(first) + " (" + hex(block.pc + 2 * agreed) + ", opcode " +
            hex(opcode_at(agreed), 4) + ")";
    if (last > first) {
      text += " or after it up to instruction " + std::to_string(last) + " (";
      for (uint32_t i = first; i < last; ++i) text += (i > first ? " " : "") + hex(opcode_at(i), 4);
      text += "; a branch and its delay slot are not cut apart)";
    }
    text += std::string(agreed ? ", every block cut shorter agreeing" : "") + ": " + found;
  }
  if (live) A::code(cpu_) = std::move(*live);
  return text;
}

void BlockChecker::time_runs(Block &block, const CpuSnap &start, uint32_t steps) {
  if (code_before_) return;  // a run that compiled the code model is not a repeatable one
  Stepper &st = engine_.stepper();
  const Engine::Stats stats = engine_.stats();
  std::vector<uint64_t> *const handed = engine_.handed_count();
  engine_.set_handed_count(nullptr);
  const uint64_t runs = block.runs;
  constexpr int kRepeats = 4;
  for (int k = 0; k < kRepeats; ++k) {
    start.give(cpu_, &st);
    bus_.replay();
    const uint64_t t0 = now_ns();
    reference(block, steps);
    interpreter_ns_ += now_ns() - t0;
    start.give(cpu_, &st);
    bus_.replay();
    bool end = false;
    const uint64_t t1 = now_ns();
    translated(block, end);
    block_ns_ += now_ns() - t1;
    timed_instructions_ += steps;
  }
  engine_.stats() = stats;
  engine_.set_handed_count(handed);
  block.runs = runs;
}

BlockRunner::Result BlockChecker::run(Engine &engine, Block &block) {
  const bool check = first_difference_.empty() && (block.runs < first_ || every_ <= 1 || block.runs % every_ == 0);
  if (!check) {
    ++unchecked_;
    BlockContext ctx;
    engine.run_block(block, ctx);
    if (ctx.executed == 0) return {};
    const bool end = engine.finish(ctx);
    return {ctx.executed, end};
  }
  ++checked_;
  Stepper &st = engine.stepper();
  CpuSnap &start = start_, &after = after_;
  start.take(cpu_, &st);
  code_before_.reset();
  bus_.record();
  armed_ = true;
  Reference ref = reference(block, block.count);
  ref.accesses = bus_.recorded();
  armed_ = false;
  after.take(cpu_, &st);
  checked_instructions_ += ref.steps;
  uint32_t executed = 0;
  const std::string diff = compare(block, start, ref, after, executed);
  const bool timed = diff.empty() && time_every_ && ++timed_ % time_every_ == 0;
  if (timed) time_runs(block, start, ref.steps);
  if (!diff.empty()) first_difference_ = locate(block, start, executed, diff);
  // The machine goes on from the interpreter's state, with the code model as the interpreter left it. (After a full
  // run found alike, and no timing run since, the CPU's cache model is the interpreter's already.)
  after.give(cpu_, &st, !(diff.empty() && executed == ref.steps && !timed));
  bus_.pass();
  return {ref.steps, ref.slice_end};
}

}  // namespace ibara::recomp
