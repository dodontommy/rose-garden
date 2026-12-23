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

void BlockChecker::Pages::clear() {
  for (uint32_t p : list) index[p] = -1;
  list.clear();
  data.clear();
}

void BlockChecker::Pages::add(uint32_t page, const uint8_t *from) {
  if (index.empty()) index.assign(kRamPages, -1);
  if (index[page] >= 0) return;
  index[page] = static_cast<int32_t>(list.size());
  list.push_back(page);
  data.insert(data.end(), from, from + kPage);
}

const uint8_t *BlockChecker::Pages::get(uint32_t page) const {
  if (index.empty() || index[page] < 0) return nullptr;
  return data.data() + static_cast<size_t>(index[page]) * kPage;
}

BlockChecker::BlockChecker(Engine &engine, ProbeBus &bus) : engine_(engine), bus_(bus), cpu_(engine.cpu()) {
  engine.stepper().set_before_compile([this] {
    if (armed_ && !code_before_) code_before_ = A::code(cpu_);
  });
  engine.set_link_budget(kChainBudget);
  touched_.assign(bus.ram().size() >> kPageShift, 0);
}

void BlockChecker::sync_shadow() {
  std::vector<uint8_t> &ram = bus_.ram();
  uint8_t *flags = bus_.ram_written();
  const size_t pages = ram.size() >> kPageShift;
  if (shadow_.size() != ram.size()) {
    shadow_ = ram;
    std::memset(flags, 0, pages);
    return;
  }
  for (size_t p = 0; p < pages; ++p)
    if (flags[p]) {
      std::memcpy(shadow_.data() + (p << kPageShift), ram.data() + (p << kPageShift), kPage);
      flags[p] = 0;
    }
}

void BlockChecker::collect_flagged(Pages *into) {
  const std::vector<uint8_t> &ram = bus_.ram();
  uint8_t *flags = bus_.ram_written();
  const size_t pages = ram.size() >> kPageShift;
  for (size_t p = 0; p < pages; ++p) {
    if (!flags[p]) continue;
    if (into) into->add(static_cast<uint32_t>(p), ram.data() + (p << kPageShift));
    if (!touched_[p]) {
      touched_[p] = 1;
      touched_list_.push_back(static_cast<uint32_t>(p));
    }
  }
}

// RAM as at the check's start, no page flagged.
void BlockChecker::ram_to_start() {
  collect_flagged(nullptr);
  std::vector<uint8_t> &ram = bus_.ram();
  for (uint32_t p : touched_list_)
    std::memcpy(ram.data() + (size_t{p} << kPageShift), shadow_.data() + (size_t{p} << kPageShift), kPage);
  std::memset(bus_.ram_written(), 0, ram.size() >> kPageShift);
}

// RAM as the interpreter's run left it, for the play to go on from; every page it or any other run wrote is flagged
// (the shadow takes them at the next check).
void BlockChecker::ram_to_after() {
  collect_flagged(nullptr);
  std::vector<uint8_t> &ram = bus_.ram();
  uint8_t *flags = bus_.ram_written();
  for (uint32_t p : touched_list_) {
    const uint8_t *a = after_ram_.get(p);
    std::memcpy(ram.data() + (size_t{p} << kPageShift), a ? a : shadow_.data() + (size_t{p} << kPageShift), kPage);
    flags[p] = 1;
    touched_[p] = 0;
  }
  for (uint32_t p : after_ram_.list) {
    std::memcpy(ram.data() + (size_t{p} << kPageShift), after_ram_.get(p), kPage);
    flags[p] = 1;
  }
  touched_list_.clear();
}

std::string BlockChecker::ram_differs(const Pages &got, const Pages &want) const {
  auto page = [&](const Pages &from, uint32_t p) {
    const uint8_t *d = from.get(p);
    return d ? d : shadow_.data() + (size_t{p} << kPageShift);
  };
  auto one = [&](uint32_t p) -> std::string {
    const uint8_t *g = page(got, p), *w = page(want, p);
    if (std::memcmp(g, w, kPage) == 0) return {};
    uint32_t i = 0;
    while (g[i] == w[i]) ++i;
    return "work RAM at " + hex(0x0C000000u + (p << kPageShift) + i) + ": interpreter " + hex(w[i], 2) + ", block " +
           hex(g[i], 2);
  };
  for (uint32_t p : got.list)
    if (std::string d = one(p); !d.empty()) return d;
  for (uint32_t p : want.list)
    if (std::string d = one(p); !d.empty()) return d;
  return {};
}

BlockChecker::Reference BlockChecker::reference(const Block &block, uint32_t limit, uint32_t budget) {
  constexpr uint32_t kBl = 0x10000000;
  Stepper &st = engine_.stepper();
  const auto &s = A::s(cpu_);
  const bool cache = A::cache_timing(cpu_);
  const size_t model = A::code(cpu_).size();
  Reference r;
  const Block *b = &block;
  uint32_t i = 0;
  while (r.steps < limit) {
    if (i == b->count) {
      // The block's end: on to the block a link would reach, where it would (Engine::link).
      if (budget == 0 || s.delay || A::trace(cpu_)) break;
      uint32_t at = 0;
      if (cache) {
        const ShDrcCode &code = A::code(cpu_);
        if (A::slot_update(cpu_) != 0 || code.size() != model) break;  // the loop compiled: no link
        at = st.at();
        if (at >= code.size() || code.desc(at).pc != s.pc) break;
      }
      const uint64_t made = engine_.stats().blocks;
      Block *next = engine_.next_block(s.pc, at);
      // Translated from RAM as the interpreter has it here, which the machine code may never see (made_, run).
      if (next && engine_.stats().blocks != made) made_.push_back(next);
      if (!next || (next->writable && !Engine::ram_same(*next))) break;
      b = next;
      i = 0;
      --budget;
      continue;
    }
    // The instructions the block holds, in order: an interrupt taken, or a branch, ends the run.
    if (s.pc != b->pc + 2 * i) break;
    const uint32_t bl = s.sr & kBl;
    if (cache) {
      r.slice_end = st.step_cache();
    } else {
      st.step();
      r.slice_end = A::icount(cpu_) <= 0;
    }
    ++r.steps;
    ++i;
    if (r.slice_end) break;
    if (!bl && (s.sr & kBl)) break;  // an interrupt taken after it: the block leaves there
  }
  return r;
}

BlockContext BlockChecker::translated(Block &block, bool &slice_end) {
  const BlockContext &ctx = engine_.run_block(block);
  const BlockContext copy = ctx;
  slice_end = copy.linked + copy.executed > 0 ? engine_.finish(copy) : false;
  return copy;
}

std::string BlockChecker::compare(Block &block, const CpuSnap &start, const Reference &ref, const CpuSnap &after,
                                  uint32_t &executed, uint32_t budget, const Pages &want_ram) {
  Stepper &st = engine_.stepper();
  std::optional<ShDrcCode> live;
  if (code_before_) {
    live = std::move(A::code(cpu_));
    A::code(cpu_) = *code_before_;
  }
  start.give(cpu_, &st);
  bus_.replay();
  engine_.set_link_budget(budget);
  bool block_end = false;
  const BlockContext ctx = translated(block, block_end);
  engine_.set_link_budget(kChainBudget);
  const size_t block_accesses = bus_.position();
  std::string diff = bus_.difference();
  executed = static_cast<uint32_t>(ctx.linked + ctx.executed);
  if (ctx.links) checked_links_ += ctx.links;
  // Compared where it is unless the interpreter must run again below (which changes the CPU's cache model).
  CpuSnap &got = got_;
  got.take(cpu_, &st, executed < ref.steps);
  got_ram_.clear();
  collect_flagged(&got_ram_);
  if (diff.empty() && executed > ref.steps)
    diff = "the block ran " + std::to_string(executed) + " instructions where the interpreter stopped after " +
           std::to_string(ref.steps);
  if (diff.empty() && executed == 0) diff = "the block ran no instruction";
  if (diff.empty()) {
    const CpuSnap *want = &after;
    const Pages *want_pages = &want_ram;
    size_t want_accesses = ref.accesses;
    bool want_end = ref.slice_end;
    CpuSnap &again = again_;
    if (executed < ref.steps) {
      // The block handed over early: the interpreter's state after as many instructions, on the same recording.
      ram_to_start();
      if (code_before_) A::code(cpu_) = *code_before_;
      start.give(cpu_, &st);
      bus_.replay();
      const Reference r2 = reference(block, executed, budget);
      again.take(cpu_, &st, false);
      want = &again;
      want_accesses = bus_.position();
      want_end = r2.slice_end;
      again_ram_.clear();
      collect_flagged(&again_ram_);
      want_pages = &again_ram_;
      if (r2.steps != executed)
        diff = "the interpreter's second run stopped after " + std::to_string(r2.steps) + " instructions, not " +
               std::to_string(executed);
      if (diff.empty() && !bus_.difference().empty()) diff = "the interpreter's second run: " + bus_.difference();
    }
    if (diff.empty()) diff = got.differs(*want);
    if (diff.empty() && block_accesses != want_accesses)
      diff = "the block made " + std::to_string(block_accesses) + " device accesses, the interpreter " +
             std::to_string(want_accesses);
    if (diff.empty() && block_end != want_end)
      diff = std::string("the slice ") + (want_end ? "ends" : "goes on") + " there for the interpreter, " +
             (block_end ? "ends" : "goes on") + " for the block";
    if (diff.empty()) diff = ram_differs(got_ram_, *want_pages);
  }
  ram_to_start();
  if (live) A::code(cpu_) = std::move(*live);
  return diff;
}

std::string BlockChecker::try_cut(Block &block, const CpuSnap &start, uint32_t budget) {
  Stepper &st = engine_.stepper();
  ram_to_start();
  if (code_before_) A::code(cpu_) = *code_before_;
  start.give(cpu_, &st);
  bus_.replay();
  Reference r = reference(block, 0xffffffffu, budget);
  r.accesses = bus_.position();
  CpuSnap a;
  a.take(cpu_, &st);
  cut_ram_.clear();
  collect_flagged(&cut_ram_);
  ram_to_start();
  uint32_t ex = 0;
  return compare(block, start, r, a, ex, budget, cut_ram_);
}

std::string BlockChecker::locate(Block &block, const CpuSnap &start, uint32_t executed, const std::string &found) {
  auto opcode_of = [](const Block &b, uint32_t i) { return (uint32_t{b.copy[2 * i]} << 8) | b.copy[2 * i + 1]; };
  std::string list;
  for (uint32_t i = 0; i < block.count; ++i)
    list += (i ? " " : "") + hex(opcode_of(block, i), 4) + (i < block.handed.size() && block.handed[i] ? "*" : "");
  std::string text = std::string(block.cache_timing ? "cache" : "interpreter") + " timing, block at " +
                     hex(block.pc) + " (" + list + "; * handed to the interpreter), stopped after " +
                     std::to_string(executed) + " (with the blocks it linked to): " + found;
  std::optional<ShDrcCode> live;
  if (code_before_) live = A::code(cpu_);
  const std::string alone = try_cut(block, start, 0);
  if (alone.empty()) {
    // The block alone agrees: the difference is in a block it links to.
    for (uint32_t k = 1; k <= kChainBudget; ++k) {
      const std::string d = try_cut(block, start, k);
      if (d.empty()) continue;
      text += "\n  the block alone agrees; with " + std::to_string(k) + " link" + (k > 1 ? "s" : "") +
              " it differs (the last block linked to is at fault, or its link): " + d;
      break;
    }
    if (live) A::code(cpu_) = std::move(*live);
    return text;
  }
  // The first instruction: the shortest block from the same start that differs too. When no shorter one differs, it
  // is among the instructions after the longest that agreed: the last one, or a branch and its delay slot (which no
  // cut separates).
  uint32_t agreed = 0;  // instructions of the longest shorter block found alike
  bool named = false;
  for (int limit = 1; limit < block.count; ++limit) {
    std::unique_ptr<Block> b = engine_.translate_alone(block.pc, block.at, limit);
    if (!b || !b->code || b->count >= block.count) continue;
    const std::string d = try_cut(*b, start, 0);
    if (!d.empty()) {
      const uint32_t at = block.pc + 2 * (b->count - 1);
      text += "\n  first at instruction " + std::to_string(b->count) + " (" + hex(at) + ", opcode " +
              hex(opcode_of(block, b->count - 1u), 4) + "), the block cut there: " + d;
      named = true;
      break;
    }
    agreed = std::max<uint32_t>(agreed, b->count);
  }
  if (!named && agreed < block.count) {
    // Every shorter block agreed: the difference is in instruction agreed + 1 or (a branch's slot) after it.
    const uint32_t first = agreed + 1, last = block.count;
    text += "\n  first at instruction " + std::to_string(first) + " (" + hex(block.pc + 2 * agreed) + ", opcode " +
            hex(opcode_of(block, agreed), 4) + ")";
    if (last > first) {
      text += " or after it up to instruction " + std::to_string(last) + " (";
      for (uint32_t i = first; i < last; ++i) text += (i > first ? " " : "") + hex(opcode_of(block, i), 4);
      text += "; a branch and its delay slot are not cut apart)";
    }
    text += std::string(agreed ? ", every block cut shorter agreeing" : "") + ", alone: " + alone;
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
    ram_to_start();
    start.give(cpu_, &st);
    bus_.replay();
    const uint64_t t0 = now_ns();
    reference(block, steps, kChainBudget);
    interpreter_ns_ += now_ns() - t0;
    ram_to_start();
    start.give(cpu_, &st);
    bus_.replay();
    bool end = false;
    const uint64_t t1 = now_ns();
    translated(block, end);
    block_ns_ += now_ns() - t1;
    timed_instructions_ += steps;
  }
  ram_to_start();
  engine_.stats() = stats;
  engine_.set_handed_count(handed);
  block.runs = runs;
}

// After a run the machine code stopped early: RAM is the interpreter's (ram_to_after), and what its instructions past
// the stop wrote the engine never saw. Marks the blocks over each byte that differs between the machine code's end
// (got_ram_, else the shadow) and the interpreter's (after_ram_), and every block the interpreter's runs translated
// (from RAM as it held it then, which no run of the machine code may have written over afterwards).
void BlockChecker::unseen_writes() {
  for (Block *b : made_)
    if (b->writable) b->checked = 0;
  const uint32_t base = engine_.direct().ram_base;
  auto page = [&](const Pages &from, uint32_t p) {
    const uint8_t *d = from.get(p);
    return d ? d : shadow_.data() + (size_t{p} << kPageShift);
  };
  auto mark = [&](uint32_t p) {
    const uint8_t *g = page(got_ram_, p), *w = page(after_ram_, p);
    uint32_t i = 0;
    while (i < kPage) {
      if (g[i] == w[i]) {
        ++i;
        continue;
      }
      uint32_t j = i + 1;
      while (j < kPage && g[j] != w[j]) ++j;
      engine_.ram_written(base + (p << kPageShift) + i, j - i);
      ++unseen_marks_;
      i = j;
    }
  };
  for (uint32_t p : got_ram_.list) mark(p);
  for (uint32_t p : after_ram_.list)
    if (!got_ram_.get(p)) mark(p);
}

BlockRunner::Result BlockChecker::run(Engine &engine, Block &block) {
  const bool check = first_difference_.empty() && (block.runs < first_ || every_ <= 1 || block.runs % every_ == 0);
  if (!check) {
    ++unchecked_;
    const BlockContext &ctx = engine.run_block(block);
    const uint32_t steps = static_cast<uint32_t>(ctx.linked + ctx.executed);
    if (steps == 0) return {};
    const bool end = engine.finish(ctx);
    return {steps, end};
  }
  ++checked_;
  Stepper &st = engine.stepper();
  CpuSnap &start = start_, &after = after_;
  sync_shadow();
  start.take(cpu_, &st);
  code_before_.reset();
  made_.clear();
  bus_.record();
  armed_ = true;
  Reference ref = reference(block, 0xffffffffu, kChainBudget);
  ref.accesses = bus_.recorded();
  armed_ = false;
  after.take(cpu_, &st);
  checked_instructions_ += ref.steps;
  // RAM as the interpreter left it, page by page, then as it was before.
  after_ram_.clear();
  collect_flagged(&after_ram_);
  ram_to_start();
  uint32_t executed = 0;
  std::string diff = bus_.poisoned();
  if (diff.empty()) diff = compare(block, start, ref, after, executed, kChainBudget, after_ram_);
  const bool timed = diff.empty() && time_every_ && ++timed_ % time_every_ == 0;
  if (timed) time_runs(block, start, ref.steps);
  if (!diff.empty()) first_difference_ = locate(block, start, executed, diff);
  ram_to_after();
  if (!diff.empty() || timed) {
    // After a difference nothing is checked any more; the timing's repeated runs (only with --time-every) may leave
    // blocks translated from RAM as neither run ends with. Every RAM block is compared again.
    engine.ram_changed();
    ++epoch_moves_;
  } else if (executed != ref.steps) {
    // The machine code stopped earlier: the interpreter's writes after that point went past the code map. Only what
    // they changed is marked, and the blocks the interpreter's runs translated, so that the epoch play trusts is
    // still the one the engine keeps (a write the engine failed to see stays unseen until its block runs again).
    unseen_writes();
  }
  // The machine goes on from the interpreter's state, with the code model as the interpreter left it. (After a full
  // run found alike, and no timing run since, the CPU's cache model is the interpreter's already.)
  after.give(cpu_, &st, !(diff.empty() && executed == ref.steps && !timed));
  bus_.pass();
  return {ref.steps, ref.slice_end};
}

}  // namespace ibara::recomp
