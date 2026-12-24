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
constexpr uint64_t kCycle = kAttosecondsPerCycle;
static_assert(kCycle == kAttosecondsPerSecond / 102'400'000);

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

// GUESS: work RAM is all zero at power-on (not yet read from MAME's source). Case m1/boot-copy-to-ram checks RAM at
// the end of frames 1 to 3, after the boot code has written only part of it; the zero rest of RAM matches the
// reference there. The screen's two bitmaps start zero: bitmap_t::allocate clears them (src/lib/util/bitmap.cpp).
Machine::Machine(Roms roms, const RtcTime &clock)
    : roms_(std::move(roms)),
      work_ram_(kWorkRamSize, 0),
      picture_(static_cast<size_t>(kScreenWidth) * kScreenHeight, 0),
      drawn_(picture_.size(), 0),
      bus_(std::make_unique<Cv1kBus>(*roms_.game, roms_.program, work_ram_, roms_.nand, roms_.sound, clock)),
      cpu_(std::make_unique<Sh3>(*bus_)),
      crc_unseen_(kWorkRamSize >> Cv1kBus::kRamPageShift, 0) {
  bus_->attach(*cpu_);
  bus_->reset();
  cpu_->reset();
}

void Machine::run_frame() {
  ++frame_;
  if (engine_) engine_->begin_frame();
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
  // earliest first. The events are the end of this frame (vertical blank), the clock chip's second, the CPU's
  // on-chip timers (TMU underflows, DMA ends), the blitter's busy timer and the end of an idle-loop spin. When a
  // device moves a timer the CPU stops after that instruction (abort_timeslice) and the earliest event is looked
  // for again; MAME then takes the CPU's own time as the scheduler's, so only events due by then fire. While the CPU
  // spins it is suspended and eats its cycles: its time moves on to each event's whole cycles.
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
    else if (engine_)
      engine_->run_until(next.cycle);
    else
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
      switch (e) {
        case kVblank:
          // The frame is done: screen_device::vblank_begin calls video_manager::frame_update, then the vertical
          // blank interrupt, irq2_line_hold (set_vblank_int; MAME queues the line change and applies it at the
          // same time).
          //
          // frame_update draws the screen into its current bitmap (screen_update), then update_quads hands that
          // bitmap to the renderer and makes the other one current, then the frame-done notifiers run. The
          // reference's trace.lua runs there: screen:pixels() reads the current bitmap, which now holds the
          // previous frame's drawing, and read_range reads work RAM through the CPU's address space, which passes
          // through speedup_r at the time of vertical blank. When the CPU is in its idle loop, that read spins it
          // for 10 us from there, so the reference's timing depends on it (docs/notes/findings.md).
          blitter.render(picture_, kScreenWidth, kScreenHeight);
          std::swap(picture_, drawn_);
          if (frame_end_ram_read_) bus_->read_work_ram_outside_cpu(end);
          cpu_->hold_irq_line(2);
          return;
        case kRtc:
          bus_->rtc().tick();
          ++rtc_ticks_;
          break;
        case kBlitter: blitter.timer_fire(); break;
        case kSpinEnd: cpu_->resume(); break;  // timed_trigger_callback -> trigger -> resume
        default: onchip.timer_fire(e - kOnChip0); break;
      }
    }
  }
}

const std::vector<int16_t> &Machine::sound() {
  Ymz770 &chip = bus_->sound();
  chip.update_through(Cv1kBus::sound_sample_at(frame_end(frame_).cycle));
  return chip.speaker();
}

void Machine::take_sound(std::vector<int16_t> &out) {
  sound();
  bus_->sound().take_speaker(out);
}

std::array<uint16_t, Machine::kEepromWords> Machine::eeprom() const {
  std::array<uint16_t, kEepromWords> words{};
  const uint16_t *data = bus_->rtc().eeprom();
  for (size_t i = 0; i < kEepromWords; ++i) words[i] = data[i];
  return words;
}

void Machine::set_eeprom(const std::array<uint16_t, kEepromWords> &words) {
  uint16_t data[kEepromWords];
  for (size_t i = 0; i < kEepromWords; ++i) data[i] = words[i];
  bus_->rtc().set_eeprom(data);
}

// The CRC of all 8 MB, from a part per page (crc32_of_pages): only the pages written since the last call are hashed
// again.
uint32_t Machine::ram_crc() const {
  static_assert(Cv1kBus::kRamPage == kCrcPageSize && kWorkRamSize % kCrcPageSize == 0);
  std::vector<uint8_t> &written = bus_->ram_written();
  page_crc_.resize(written.size());
  for (size_t i = 0; i < written.size(); ++i) {
    if (!written[i] && !crc_unseen_[i]) continue;
    note_unseen(i);  // a flag the quick state has not seen yet
    written[i] = 0;
    crc_unseen_[i] = 0;
    page_crc_[i] = crc32_page(work_ram_.data() + i * kCrcPageSize);
  }
  return crc32_of_pages(page_crc_.data(), page_crc_.size());
}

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
