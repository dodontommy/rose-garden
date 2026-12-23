// Machine::run_frame (runner/machine.cpp) line for line, with the Engine running the CPU (see play_machine.h).
#include "play_machine.h"

#include <initializer_list>
#include <utility>

#include "crc32.h"

namespace ibara::recomp {
namespace {

constexpr int64_t kAttosecondsPerSecond = 1'000'000'000'000'000'000;
constexpr uint64_t kCycle = kAttosecondsPerCycle;
constexpr uint64_t kCyclesPerSecond = 102'400'000;

When frame_end(uint64_t n) {
  const auto period = static_cast<uint64_t>(static_cast<int64_t>(kAttosecondsPerSecond / 60.024));
  const uint64_t whole = period / kCycle, part = period % kCycle;
  return {n * whole + (n * part) / kCycle, (n * part) % kCycle};
}

}  // namespace

PlayMachine::PlayMachine(Roms roms, const RtcTime &clock, bool cache_timing, bool probe)
    : roms_(std::move(roms)), work_ram_(Machine::kWorkRamSize, 0), probed_(probe) {
  bus_ = std::make_unique<Cv1kBus>(*roms_.game, roms_.program, work_ram_, roms_.nand, roms_.sound, clock);
  const uint32_t idle_ram = Cv1kBus::kRamBase + roms_.game->idle_ram_offset;
  probe_ = std::make_unique<ProbeBus>(*bus_, roms_.program, work_ram_, idle_ram);
  if (probe) {
    cpu_ = std::make_unique<Sh3>(*probe_);
    probe_->attach(*cpu_);
  } else {
    cpu_ = std::make_unique<Sh3>(*bus_);
    picture_.assign(static_cast<size_t>(Machine::kScreenWidth) * Machine::kScreenHeight, 0);
  }
  code_ = std::make_unique<Cv1kCodeMemory>(roms_.program, work_ram_, idle_ram);
  // The machine code reaches the board's RAM itself in both: in the proof, the ProbeBus sees only what it does not.
  engine_ = std::make_unique<Engine>(*cpu_, *code_, bus_->direct);
  if (probe) engine_->stepper().set_fetch_flag(probe_->fetch_flag());
  bus_->attach(*cpu_);
  bus_->reset();
  cpu_->reset();
  cpu_->set_cache_timing(cache_timing);
}

uint32_t PlayMachine::ram_crc() const { return crc32(0, work_ram_.data(), work_ram_.size()); }

void PlayMachine::run_frame() {
  ++frame_;
  auto port = [this](std::initializer_list<Button> bits) {
    uint8_t v = 0xff, bit = 1;
    for (Button b : bits) {
      if (buttons_[static_cast<size_t>(b)]) v = static_cast<uint8_t>(v & ~bit);
      bit = static_cast<uint8_t>(bit << 1);
    }
    return v;
  };
  using B = Button;
  bus_->set_inputs(port({B::service1, B::test, B::coin1, B::coin2, B::start1, B::start2}),
                   port({B::p1_up, B::p1_down, B::p1_left, B::p1_right, B::p1_b1, B::p1_b2, B::p1_b3, B::p1_b4}),
                   port({B::p2_up, B::p2_down, B::p2_left, B::p2_right, B::p2_b1, B::p2_b2, B::p2_b3, B::p2_b4}));

  const When end = frame_end(frame_);
  Sh7709sOnChip &onchip = bus_->onchip();
  Cv1kBlitter &blitter = bus_->blitter();
  enum Event { kVblank, kRtc, kBlitter, kSpinEnd, kOnChip0, kNone = kOnChip0 + Sh7709sOnChip::kTimerCount };
  // The earliest event and its time; of events due at the same time, the first in Event's order.
  auto earliest = [&](When &when) {
    int found = kVblank;
    when = end;
    auto consider = [&](int e, const When &t) {
      if (t < when) {
        found = e;
        when = t;
      }
    };
    consider(kRtc, When{(rtc_ticks_ + 1) * kCyclesPerSecond, 0});
    if (const std::optional<When> &t = blitter.timer_expiry()) consider(kBlitter, *t);
    if (const std::optional<When> t = cpu_->spin_end()) consider(kSpinEnd, *t);
    for (int i = 0; i < Sh7709sOnChip::kTimerCount; ++i)
      if (const std::optional<uint64_t> t = onchip.timer_expiry(i)) consider(kOnChip0 + i, When{*t, 0});
    return found;
  };

  for (;;) {
    When next;
    earliest(next);
    if (cpu_->suspended())
      cpu_->eat_until(next.cycle);
    else
      engine_->run_until(next.cycle);
    When base = next;
    if (cpu_->timeslice_aborted()) {
      const When local{cpu_->cycles(), 0};
      if (local < base) base = local;
    }
    for (;;) {
      When when;
      const int e = earliest(when);
      if (!(when <= base)) break;
      switch (e) {
        case kVblank:
          // The picture is drawn only in a speed run (Cv1kBlitter::render changes nothing); the rest is Machine's.
          if (!probed_) blitter.render(picture_, Machine::kScreenWidth, Machine::kScreenHeight);
          bus_->read_work_ram_outside_cpu(end);
          cpu_->hold_irq_line(2);
          return;
        case kRtc:
          bus_->rtc().tick();
          ++rtc_ticks_;
          break;
        case kBlitter: blitter.timer_fire(); break;
        case kSpinEnd: cpu_->resume(); break;
        default: onchip.timer_fire(e - kOnChip0); break;
      }
    }
  }
}

}  // namespace ibara::recomp
