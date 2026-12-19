// The CV1000 board as the runner models it: memory, inputs, and one video frame per step.
// The CPU, blitter, NAND, clock/EEPROM chip and sound chip are added behind this object.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "roms.h"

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
  static constexpr uint32_t kWorkRamBase = 0x0C000000;
  static constexpr size_t kWorkRamSize = 8 * 1024 * 1024;
  static constexpr int kScreenWidth = 320;   // the board's own orientation, before the 270 degree rotation
  static constexpr int kScreenHeight = 240;

  // Power-on state. Takes the ROM set it runs.
  explicit Machine(Roms roms);

  // Held from now on until released; the game sees it in the next frame emulated.
  void set_button(Button b, bool down) { buttons_[static_cast<size_t>(b)] = down; }

  // Emulates one video frame, up to where MAME's frame-done notification would fire.
  void run_frame();
  uint64_t frame() const { return frame_; }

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
  std::array<bool, static_cast<size_t>(Button::count)> buttons_{};
  uint64_t frame_ = 0;
};

}  // namespace ibara
