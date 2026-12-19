#include "machine.h"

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

}  // namespace

std::optional<Button> button_from_name(std::string_view name) {
  for (size_t i = 0; i < std::size(kButtonNames); ++i)
    if (kButtonNames[i] == name) return static_cast<Button>(i);
  return std::nullopt;
}

// GUESS: work RAM and the picture are all zero at power-on (MAME allocates both zero-filled, as far as known; not
// yet read from its source). Case m0/blank-screen-before-first-picture compares the picture's hash with the
// reference over the frames before the game first draws (docs/notes/findings.md).
Machine::Machine(Roms roms)
    : roms_(std::move(roms)),
      work_ram_(kWorkRamSize, 0),
      picture_(static_cast<size_t>(kScreenWidth) * kScreenHeight, 0) {}

void Machine::run_frame() {
  // No devices yet: nothing changes memory or the picture.
  ++frame_;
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
