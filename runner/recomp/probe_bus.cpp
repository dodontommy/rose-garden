#include "probe_bus.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <vector>

#include "sh3_access.h"
#include "state.h"
#include "translator.h"

namespace ibara::recomp {
namespace {

using A = Sh3Access;
constexpr uint32_t kRamBase = 0x0C000000, kRamSize = 0x800000, kRomRegion = 0x400000;

std::string hex(uint64_t v, int digits = 8) {
  char b[24];
  std::snprintf(b, sizeof b, "%0*" PRIX64, digits, v);
  return b;
}

// What the poisoning flips around a device access: every register a block may hold in a host register across one
// (translator.cpp), and SR's bits the block changes (T, S, Q, M; never BL or the interrupt mask, which a device reads).
constexpr uint32_t kPoison = 0x5A3C96E1u, kPoisonSr = 0x00000303u;

}  // namespace

bool same_cache(const Sh7709sCache &a, const Sh7709sCache &b) {
  // Alike byte for byte is alike; otherwise by the saved state, as the object's bytes hold padding that need not match.
  if (std::memcmp(&a, &b, sizeof a) == 0) return true;
  std::vector<uint8_t> x, y;
  StateWriter wx(x), wy(y);
  a.save(wx);
  b.save(wy);
  return x == y;
}

void DeviceSide::take(Sh3 &c) {
  icount = A::icount(c);
  slice_stolen = A::slice_stolen(c);
  pending_irq = A::pending_irq(c);
  aborted = A::aborted(c);
  test_irq = A::test_irq(c);
  spin_end = A::spin_end(c);
  tra = A::tra(c);
  expevt = A::expevt(c);
  intevt = A::intevt(c);
  intevt2 = A::intevt2(c);
  std::memcpy(priority, A::exception_priority(c), sizeof priority);
  std::memcpy(requesting, A::exception_requesting(c), sizeof requesting);
  std::memcpy(line_state, A::irq_line_state(c), sizeof line_state);
  std::memcpy(line_held, A::irq_line_held(c), sizeof line_held);
}

void DeviceSide::give(Sh3 &c) const {
  A::icount(c) = icount;
  A::slice_stolen(c) = slice_stolen;
  A::pending_irq(c) = pending_irq;
  A::aborted(c) = aborted;
  A::test_irq(c) = test_irq;
  A::spin_end(c) = spin_end;
  A::tra(c) = tra;
  A::expevt(c) = expevt;
  A::intevt(c) = intevt;
  A::intevt2(c) = intevt2;
  std::memcpy(A::exception_priority(c), priority, sizeof priority);
  std::memcpy(A::exception_requesting(c), requesting, sizeof requesting);
  std::memcpy(A::irq_line_state(c), line_state, sizeof line_state);
  std::memcpy(A::irq_line_held(c), line_held, sizeof line_held);
}

std::string DeviceSide::differs(const DeviceSide &o) const {
  if (icount != o.icount) return "icount";
  if (slice_stolen != o.slice_stolen) return "slice_stolen";
  if (pending_irq != o.pending_irq) return "pending_irq";
  if (aborted != o.aborted) return "aborted";
  if (test_irq != o.test_irq) return "test_irq";
  if (spin_end.has_value() != o.spin_end.has_value() ||
      (spin_end && (spin_end->cycle != o.spin_end->cycle || spin_end->frac != o.spin_end->frac)))
    return "spin_end";
  if (tra != o.tra) return "tra";
  if (expevt != o.expevt) return "expevt";
  if (intevt != o.intevt) return "intevt";
  if (intevt2 != o.intevt2) return "intevt2";
  if (std::memcmp(priority, o.priority, sizeof priority)) return "exception_priority";
  if (std::memcmp(requesting, o.requesting, sizeof requesting)) return "exception_requesting";
  if (std::memcmp(line_state, o.line_state, sizeof line_state)) return "irq_line_state";
  if (std::memcmp(line_held, o.line_held, sizeof line_held)) return "irq_line_held";
  return {};
}

void ProbeBus::pass() { mode_ = Mode::pass; }

void ProbeBus::record() {
  log_.clear();
  sides_.clear();
  caches_.clear();
  ram_writes_.clear();
  position_ = 0;
  difference_.clear();
  poisoned_.clear();
  mode_ = Mode::record;
}

void ProbeBus::replay() {
  position_ = 0;
  difference_.clear();
  mode_ = Mode::replay;
}

bool ProbeBus::in_ram(uint32_t a, int size) const {
  const uint32_t off = a - kRamBase;
  return off < kRamSize && kRamSize - off >= static_cast<uint32_t>(size);
}

bool ProbeBus::plain(uint32_t a, bool write) const {
  if (write) return in_ram(a, 1);
  if ((a & ~7u) == idle_ram_) return false;  // speedup_r spins the CPU
  return a - kRamBase < kRamSize || a < kRomRegion;
}

void ProbeBus::note_ram_write(int size, uint32_t a, uint32_t data) {
  RamWrite w{};
  w.offset = a - kRamBase;
  w.size = static_cast<uint8_t>(size);
  for (int i = 0; i < size; ++i) w.after[i] = static_cast<uint8_t>(data >> (8 * (size - 1 - i)));
  ram_writes_.push_back(w);
}

uint32_t ProbeBus::forward(bool write, int size, uint32_t a, uint32_t data) {
  ++depth_;
  uint32_t v = 0;
  if (write) {
    if (size == 1) board_.write8(a, static_cast<uint8_t>(data));
    if (size == 2) board_.write16(a, static_cast<uint16_t>(data));
    if (size == 4) board_.write32(a, data);
  } else {
    if (size == 1) v = board_.read8(a);
    if (size == 2) v = board_.read16(a);
    if (size == 4) v = board_.read32(a);
  }
  --depth_;
  return v;
}

void ProbeBus::fail(const std::string &what) {
  if (difference_.empty()) difference_ = what;
}

uint32_t ProbeBus::access(bool write, int size, uint32_t a, uint32_t data) {
  if (mode_ == Mode::pass || !cpu_) return forward(write, size, a, data);
  if (depth_ > 0) {
    // A device's own access while it handles the CPU's (the DMA): its writes into RAM are part of the recording.
    if (mode_ == Mode::record && write && in_ram(a, size)) note_ram_write(size, a, data);
    return forward(write, size, a, data);
  }
  // An instruction fetch or the code model's read is not the program's access, so not compared; plain memory is
  // compared in RAM after the run, not access by access (the blocks reach RAM themselves).
  if (fetching_ || plain(a, write)) return forward(write, size, a, data);
  if (mode_ == Mode::record) {
    Access e{write, static_cast<uint8_t>(size), a, data, cpu_->now(), cpu_->pc()};
    const bool cache = write && a >= 0xf0000000u && A::cache_timing(*cpu_);
    e.side = static_cast<int32_t>(sides_.size());
    sides_.emplace_back().take(*cpu_);
    if (cache) {
      e.cache = static_cast<int32_t>(caches_.size());
      caches_.push_back(A::cache(*cpu_));
    }
    // The registers a block keeps in host registers across this access are poisoned while the device runs: one that
    // read them would act otherwise, and the play part from the runner's Machine at the frame's end.
    auto &s = A::s(*cpu_);
    uint32_t *const regs[] = {&s.r[0], &s.r[1], &s.r[2],  &s.r[3],  &s.r[4],  &s.r[5], &s.r[6], &s.r[7],
                              &s.r[8], &s.r[9], &s.r[10], &s.r[11], &s.r[12], &s.r[13], &s.r[14], &s.r[15],
                              &s.pr,   &s.gbr, &s.mach,   &s.macl};
    for (uint32_t *r : regs) *r ^= kPoison;
    s.sr ^= kPoisonSr;
    const uint32_t sr = s.sr;
    uint32_t poisoned[20];
    for (size_t i = 0; i < 20; ++i) poisoned[i] = *regs[i];
    e.posts_begin = static_cast<uint32_t>(ram_writes_.size());
    const uint32_t v = forward(write, size, a, data);
    e.posts_end = static_cast<uint32_t>(ram_writes_.size());
    for (size_t i = 0; i < 20 && poisoned_.empty(); ++i)
      if (*regs[i] != poisoned[i]) poisoned_ = "register " + std::to_string(i) + " (R0-R15, PR, GBR, MACH, MACL)";
    if (poisoned_.empty() && ((s.sr ^ sr) & kPoisonSr)) poisoned_ = "SR's T, S, Q or M";
    if (!poisoned_.empty())
      poisoned_ = "a device changed " + poisoned_ + " during " + (write ? "a write to " : "a read of ") + hex(a);
    // The machine code notices RAM written during a device access only after a write to the DMAC (may_reach_ram).
    if (poisoned_.empty() && e.posts_end > e.posts_begin && !(write && may_reach_ram(a)))
      poisoned_ = std::string("a device wrote work RAM during ") + (write ? "a write to " : "a read of ") + hex(a) +
                  ", which the recompiler takes to leave RAM alone (translator.h, may_reach_ram)";
    for (uint32_t *r : regs) *r ^= kPoison;
    s.sr ^= kPoisonSr;
    if (!write) e.data = v;
    sides_.emplace_back().take(*cpu_);
    if (cache) caches_.push_back(A::cache(*cpu_));
    log_.push_back(e);
    return v;
  }
  // Replay.
  auto describe = [](bool w, int sz, uint32_t ad, uint32_t d, uint64_t now, uint32_t pc) {
    return std::string(w ? "write" : "read") + std::to_string(sz * 8) + " " + hex(ad) + (w ? " = " + hex(d) : "") +
           " at cycle " + std::to_string(now) + " with pc() " + hex(pc);
  };
  const uint64_t now = cpu_->now();
  const uint32_t pc = cpu_->pc();
  if (!difference_.empty()) return 0;
  if (position_ >= log_.size()) {
    fail("a device access the interpreter did not make: " + describe(write, size, a, data, now, pc));
    return 0;
  }
  const Access &e = log_[position_];
  auto want = [&] { return describe(e.write, e.size, e.address, e.data, e.now, e.pc); };
  if (e.write != write || e.size != size || e.address != a || (write && e.data != data) || e.now != now ||
      e.pc != pc) {
    fail("device access " + std::to_string(position_ + 1) + ": the interpreter made " + want() + ", the block " +
         describe(write, size, a, write ? data : e.data, now, pc));
    return 0;
  }
  ++position_;
  DeviceSide here;
  here.take(*cpu_);
  const std::string d = here.differs(sides_[static_cast<size_t>(e.side)]);
  if (!d.empty()) {
    fail("device access " + std::to_string(position_) + " (" + want() + "): the CPU's " + d + " differs before it");
    return 0;
  }
  sides_[static_cast<size_t>(e.side) + 1].give(*cpu_);
  if (e.cache >= 0) {
    if (!same_cache(A::cache(*cpu_), caches_[static_cast<size_t>(e.cache)])) {
      fail("device access " + std::to_string(position_) + " (" + want() + "): the cache model differs before it");
      return 0;
    }
    A::cache(*cpu_) = caches_[static_cast<size_t>(e.cache) + 1];
  }
  // What the device wrote into RAM meanwhile, again.
  uint8_t *const flags = board_.direct.ram_written;
  for (uint32_t k = e.posts_begin; k < e.posts_end; ++k) {
    const RamWrite &w = ram_writes_[k];
    std::memcpy(ram_.data() + w.offset, w.after, w.size);
    if (flags) {
      flags[w.offset >> kRamPageShift] = 1;
      flags[(w.offset + w.size - 1) >> kRamPageShift] = 1;
    }
  }
  return write ? 0 : e.data;
}

}  // namespace ibara::recomp
