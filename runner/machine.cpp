#include "machine.h"

#include <initializer_list>
#include <utility>

#include "crc32.h"

namespace ibara {
namespace {

constexpr std::string_view kButtonNames[] = {
    "coin1", "coin2", "start1", "start2", "service1", "test",
    "p1_up", "p1_down", "p1_left", "p1_right", "p1_b1", "p1_b2", "p1_b3", "p1_b4",
    "p2_up", "p2_down", "p2_left", "p2_right", "p2_b1", "p2_b2", "p2_b3", "p2_b4",
};
static_assert(std::size(kButtonNames) == static_cast<size_t>(Button::count));

constexpr int64_t kAttosecondsPerSecond = 1'000'000'000'000'000'000;
constexpr uint64_t kCycle = kAttosecondsPerSecond / 102'400'000;  // attoseconds per CPU cycle

// A time since power-on: whole CPU cycles and the attoseconds past them.
struct When {
  uint64_t cycle = 0, frac = 0;
  bool operator<(const When &o) const { return cycle != o.cycle ? cycle < o.cycle : frac < o.frac; }
  bool operator<=(const When &o) const { return !(o < *this); }
};

// Where frame `n` ends (docs/notes/findings.md, "Where a frame ends").
//
// MAME's screen for the CV1000 is set_refresh(HZ_TO_ATTOSECONDS(60.024)) with no raw timing, so vertical blank
// starts, and the frame-done notification fires, every 1e18 / 60.024 attoseconds (truncated). The CPU runs at
// 102.4 MHz, 9,765,625,000 attoseconds a cycle, and MAME's scheduler lets it start an instruction only while its
// cycle count is below the next event's time in whole cycles: floor(n * period / cycle).
When frame_end(uint64_t n) {
  const auto period = static_cast<uint64_t>(static_cast<int64_t>(kAttosecondsPerSecond / 60.024));
  const uint64_t whole = period / kCycle, part = period % kCycle;  // n * part fits 64 bits for n below 1.8e9
  return {n * whole + (n * part) / kCycle, (n * part) % kCycle};
}

// The clock chip's timer fires every second from power-on (rtc9701_device::device_start:
// attotime::from_hz(clock() / XTAL(32'768)) with a 32,768 Hz clock), 102,400,000 CPU cycles exactly.
constexpr uint64_t kCyclesPerSecond = 102'400'000;

}  // namespace

std::optional<Button> button_from_name(std::string_view name) {
  for (size_t i = 0; i < std::size(kButtonNames); ++i)
    if (kButtonNames[i] == name) return static_cast<Button>(i);
  return std::nullopt;
}

// GUESS: work RAM and the picture are all zero at power-on (MAME allocates both zero-filled, as far as known; not
// yet read from its source). Case m1/boot-copy-to-ram checks RAM at the end of frames 1 to 3, after the boot code
// has written only part of it; the zero rest of RAM matches the reference there.
Machine::Machine(Roms roms, const RtcTime &clock)
    : roms_(std::move(roms)),
      work_ram_(kWorkRamSize, 0),
      picture_(static_cast<size_t>(kScreenWidth) * kScreenHeight, 0),
      bus_(std::make_unique<Cv1kBus>(roms_.program, work_ram_, roms_.nand, clock)),
      cpu_(std::make_unique<Sh3>(*bus_)) {
  bus_->onchip().attach(*cpu_);
  bus_->reset();
  cpu_->reset();
}

void Machine::run_frame() {
  ++frame_;
  // PORT_C: service 1, test (Service 2), coin 1, coin 2, start 1, start 2, then two unused bits; PORT_D and PORT_L:
  // up, down, left, right, buttons 1 to 4 of players 1 and 2. All active low.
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

  // MAME's device_scheduler::timeslice: the CPU runs up to the earliest event, then every event due by then fires,
  // earliest first. The events are the end of this frame (vertical blank), the clock chip's second and the CPU's
  // on-chip timers (TMU underflows, DMA ends). When a register write moves an on-chip timer the CPU stops after
  // that instruction (abort_timeslice) and the earliest event is looked for again; MAME then takes the CPU's own
  // time as the scheduler's, so only events due by then fire.
  const When end = frame_end(frame_);
  Sh7709sOnChip &onchip = bus_->onchip();
  enum Event { kVblank, kRtc, kOnChip0, kNone = kOnChip0 + Sh7709sOnChip::kTimerCount };
  auto event_time = [&](int e, When &when) {
    switch (e) {
      case kVblank: when = end; return true;
      case kRtc: when = {(rtc_ticks_ + 1) * kCyclesPerSecond, 0}; return true;
      default: {
        const std::optional<uint64_t> t = onchip.timer_expiry(e - kOnChip0);
        if (!t) return false;
        when = {*t, 0};
        return true;
      }
    }
  };
  auto earliest = [&](When &when) {
    int found = kNone;
    for (int e = kVblank; e < kNone; ++e) {
      When t;
      if (event_time(e, t) && (found == kNone || t < when)) {
        found = e;
        when = t;
      }
    }
    return found;
  };

  for (;;) {
    When next;
    earliest(next);
    cpu_->run_until(next.cycle);
    When base = next;
    if (cpu_->timeslice_aborted()) {
      const When local{cpu_->cycles(), 0};
      if (local < base) base = local;
    }
    for (;;) {
      When when;
      const int e = earliest(when);
      if (!(when <= base)) break;
      if (e == kVblank) {
        // The frame is done. The vertical blank interrupt: irq2_line_hold (set_vblank_int); MAME queues the line
        // change and applies it at the same time.
        cpu_->hold_irq_line(2);
        return;
      }
      if (e == kRtc) {
        bus_->rtc().tick();
        ++rtc_ticks_;
      } else {
        onchip.timer_fire(e - kOnChip0);
      }
    }
  }
}

uint32_t Machine::ram_crc() const { return crc32(0, work_ram_.data(), work_ram_.size()); }

uint32_t Machine::picture_crc() const {
  // Three bytes per pixel, blue, green, red: MAME's bitmap_rgb32 pixel in memory order without its top byte.
  std::vector<uint8_t> row(static_cast<size_t>(kScreenWidth) * 3);
  uint32_t crc = 0;
  for (int y = 0; y < kScreenHeight; ++y) {
    const uint32_t *src = picture_.data() + static_cast<size_t>(y) * kScreenWidth;
    for (int x = 0; x < kScreenWidth; ++x) {
      row[x * 3 + 0] = static_cast<uint8_t>(src[x]);
      row[x * 3 + 1] = static_cast<uint8_t>(src[x] >> 8);
      row[x * 3 + 2] = static_cast<uint8_t>(src[x] >> 16);
    }
    crc = crc32(crc, row.data(), row.size());
  }
  return crc;
}

}  // namespace ibara
