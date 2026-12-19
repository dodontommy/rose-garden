// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// Adapted from MAME 0.289 src/mame/cave/cv1k_v.cpp (see cv1k_blitter.h).
#include "cv1k_blitter.h"

#include <cstdio>

namespace ibara {
namespace {

constexpr uint32_t kFirmwareBits = 2323240;
constexpr size_t kFirmwareBytes = 290405;

void combine(uint32_t &reg, uint32_t data, uint32_t mask) { reg = (reg & ~mask) | (data & mask); }

}  // namespace

// device_start: the firmware buffer is zeroed, no version known.
Cv1kBlitter::Cv1kBlitter() : firmware_(kFirmwareBytes, 0) {}

// blitter_r. 0x50 is the DSW port: its four switches default to 0 and the other bits are unused (IP_ACTIVE_HIGH),
// so it reads 0.
uint32_t Cv1kBlitter::read(uint32_t offset) const {
  switch (offset) {
    case 0x10: return busy_ ? 0x00000000 : 0x00000010;  // gfx_ready_r
    case 0x24: return 0xffffffff;
    case 0x28: return 0xffffffff;
    case 0x50: return 0;
    default: return 0;
  }
}

// blitter_w
void Cv1kBlitter::write(uint32_t offset, uint32_t data, uint32_t mask) {
  switch (offset) {
    case 0x04:  // gfx_exec_w
      if ((mask & 0xff) && (data & 1) && !reported_exec_) {
        reported_exec_ = true;
        std::fprintf(stderr, "ibara-headless: the game started a blit, which is not modelled\n");
      }
      break;
    case 0x08: combine(gfx_addr_, data, mask); break;
    case 0x14: combine(gfx_scroll_x_, data, mask); break;
    case 0x18: combine(gfx_scroll_y_, data, mask); break;
    case 0x40: combine(gfx_clip_x_, data, mask); break;
    case 0x44: combine(gfx_clip_y_, data, mask); break;
    default: break;  // MAME only logs
  }
}

// fpga_w: the game shifts the FPGA's configuration in one bit per rising clock edge while CE is high.
void Cv1kBlitter::fpga_w(uint8_t data) {
  // data & 0x08 = CE, data & 0x10 = CLK, data & 0x20 = DATA
  if ((data & 0x08) && !(firmware_port_ & 0x10) && (data & 0x10)) {
    if (firmware_pos_ < kFirmwareBits && (data & 0x20))
      firmware_[firmware_pos_ >> 3] |= static_cast<uint8_t>(1 << (firmware_pos_ & 7));
    firmware_pos_++;
  }
  firmware_port_ = data;

  if (firmware_pos_ == kFirmwareBits) {
    uint8_t checksum = 0;
    for (uint8_t c : firmware_) checksum = static_cast<uint8_t>(checksum + c);
    switch (checksum) {
      case 0x03: firmware_version_ = 0; break;  // FW_A
      case 0x3e: firmware_version_ = 1; break;  // FW_B
      case 0xf9: firmware_version_ = 2; break;  // FW_C
      case 0xe1: firmware_version_ = 3; break;  // FW_D
      default: firmware_version_ = -1; break;
    }
  }
}

}  // namespace ibara
