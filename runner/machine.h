// The CV1000 board as the runner models it: the SH-3, its bus, inputs, and one video frame per step.
// The devices sit behind this object (cv1k_bus.h); the machine runs the CPU between the events MAME's scheduler
// would stop it for.
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "cv1k_bus.h"
#include "roms.h"
#include "sh3.h"

namespace ibara {

// The buttons a scenario can press (docs/spec/trace-format.md).
enum class Button : uint8_t {
  coin1, coin2, start1, start2, service1, test,
  p1_up, p1_down, p1_left, p1_right, p1_b1, p1_b2, p1_b3, p1_b4,
  p2_up, p2_down, p2_left, p2_right, p2_b1, p2_b2, p2_b3, p2_b4,
  count
};

std::optional<Button> button_from_name(std::string_view name);

class Machine {
 public:
  static constexpr uint32_t kWorkRamBase = Cv1kBus::kRamBase;
  static constexpr size_t kWorkRamSize = Cv1kBus::kRamSize;
  static constexpr int kScreenWidth = 320;   // the board's own orientation, before the 270 degree rotation
  static constexpr int kScreenHeight = 240;

  // Power-on state. Takes the ROM set it runs and the time the clock chip holds at power-on.
  Machine(Roms roms, const RtcTime &clock);
  Machine(const Machine &) = delete;
  Machine &operator=(const Machine &) = delete;

  // Held from now on until released; the game sees it in the next frame emulated.
  void set_button(Button b, bool down) { buttons_[static_cast<size_t>(b)] = down; }

  // Emulates one video frame, up to where MAME's frame-done notification fires (the start of vertical blank).
  void run_frame();
  uint64_t frame() const { return frame_; }

  // While set, every instruction the CPU executes is written to `file` (Sh3::set_trace). Null stops it.
  void set_cpu_trace(std::FILE *file) { cpu_->set_trace(file); }
  bool cpu_trace_failed() const { return cpu_->trace_failed(); }

  // Work RAM in address order (big-endian memory as the SH-3 sees it).
  const std::vector<uint8_t> &work_ram() const { return work_ram_; }
  // The visible picture, row by row, one 0x00RRGGBB value per pixel like MAME's bitmap_rgb32.
  const std::vector<uint32_t> &picture() const { return picture_; }

  // The hashes a trace line carries (docs/spec/trace-format.md).
  uint32_t ram_crc() const;
  uint32_t picture_crc() const;

 private:
  Roms roms_;
  std::vector<uint8_t> work_ram_;
  std::vector<uint32_t> picture_;
  std::unique_ptr<Cv1kBus> bus_;
  std::unique_ptr<Sh3> cpu_;
  std::array<bool, static_cast<size_t>(Button::count)> buttons_{};
  uint64_t frame_ = 0;
  uint64_t rtc_ticks_ = 0;  // seconds the clock chip has counted since power-on
};

}  // namespace ibara
