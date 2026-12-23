#include "probe_bus.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <vector>

#include "sh3_access.h"
#include "state.h"

namespace ibara::recomp {
namespace {

using A = Sh3Access;
constexpr uint32_t kRamBase = 0x0C000000, kRamSize = 0x800000, kRomRegion = 0x400000;

std::string hex(uint64_t v, int digits = 8) {
  char b[24];
  std::snprintf(b, sizeof b, "%0*" PRIX64, digits, v);
  return b;
}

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
  position_ = 0;
  difference_.clear();
  mode_ = Mode::record;
}

void ProbeBus::replay() {
  position_ = 0;
  difference_.clear();
  mode_ = Mode::replay;
}

bool ProbeBus::plain(uint32_t a) const {
  if ((a & ~7u) == idle_ram_) return false;  // speedup_r spins the CPU
  return a - kRamBase < kRamSize || a < kRomRegion;
}

uint32_t ProbeBus::plain_read(int size, uint32_t a) const {
  uint32_t v = 0;
  for (int i = 0; i < size; ++i) {
    const uint32_t b = a + static_cast<uint32_t>(i);
    const uint8_t x = b - kRamBase < kRamSize ? ram_[b - kRamBase] : rom_[b % rom_.size()];
    v = (v << 8) | x;
  }
  return v;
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
  if (depth_ > 0 || mode_ == Mode::pass || !cpu_) return forward(write, size, a, data);
  if (fetching_) {
    // An instruction fetch or the code model's read: not the program's access, so not compared. In a replay it must
    // not reach a device a second time.
    if (mode_ == Mode::replay && !write && plain(a)) return plain_read(size, a);
    return forward(write, size, a, data);
  }
  if (mode_ == Mode::record) {
    Access e{write, static_cast<uint8_t>(size), a, data, cpu_->now(), cpu_->pc()};
    const bool device = !plain(a);
    const bool cache = write && a >= 0xf0000000u && A::cache_timing(*cpu_);
    if (device) {
      e.side = static_cast<int32_t>(sides_.size());
      sides_.emplace_back().take(*cpu_);
    }
    if (cache) {
      e.cache = static_cast<int32_t>(caches_.size());
      caches_.push_back(A::cache(*cpu_));
    }
    const uint32_t v = forward(write, size, a, data);
    if (!write) e.data = v;
    if (device) sides_.emplace_back().take(*cpu_);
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
    fail("an access the interpreter did not make: " + describe(write, size, a, data, now, pc));
    return 0;
  }
  const Access &e = log_[position_];
  auto want = [&] { return describe(e.write, e.size, e.address, e.data, e.now, e.pc); };
  if (e.write != write || e.size != size || e.address != a || (write && e.data != data) || e.now != now ||
      e.pc != pc) {
    fail("access " + std::to_string(position_ + 1) + ": the interpreter made " + want() + ", the block " +
         describe(write, size, a, write ? data : e.data, now, pc));
    return 0;
  }
  ++position_;
  if (e.side >= 0) {
    DeviceSide here;
    here.take(*cpu_);
    const std::string d = here.differs(sides_[static_cast<size_t>(e.side)]);
    if (!d.empty()) {
      fail("access " + std::to_string(position_) + " (" + want() + "): the CPU's " + d + " differs before it");
      return 0;
    }
    sides_[static_cast<size_t>(e.side) + 1].give(*cpu_);
  }
  if (e.cache >= 0) {
    if (!same_cache(A::cache(*cpu_), caches_[static_cast<size_t>(e.cache)])) {
      fail("access " + std::to_string(position_) + " (" + want() + "): the cache model differs before it");
      return 0;
    }
    A::cache(*cpu_) = caches_[static_cast<size_t>(e.cache) + 1];
  }
  return write ? 0 : e.data;
}

}  // namespace ibara::recomp
