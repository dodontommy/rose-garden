// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// The CV1000's blitter (an Altera FPGA) as MAME 0.289 models it, for what the game has used so far: the FPGA
// configuration port on the SH-3's port J and the register window at 0x18000000-0x18000057. Adapted from MAME's
// src/mame/cave/cv1k_v.cpp.
//
// Drawing is not modelled yet: a write that starts a blit (bit 0 of register 0x04) is reported on stderr and
// otherwise does nothing, and the blitter never reports busy.
#pragma once
#include <cstdint>
#include <vector>

namespace ibara {

class Cv1kBlitter {
 public:
  static constexpr uint32_t kBase = 0x18000000;
  static constexpr uint32_t kLast = 0x18000057;

  Cv1kBlitter();
  void reset() { busy_ = false; }

  // The registers are 32-bit handlers (blitter_r / blitter_w): `offset` is the byte offset of the 32-bit word in
  // the window, `mask` the bytes the access covers.
  uint32_t read(uint32_t offset) const;
  void write(uint32_t offset, uint32_t data, uint32_t mask);

  // Port J: fpga_r / fpga_w.
  uint8_t fpga_r() const { return 0xff; }
  void fpga_w(uint8_t data);

  // FW_A..FW_D as 0..3, or -1 while no recognised configuration has been loaded.
  int firmware_version() const { return firmware_version_; }

 private:
  uint32_t gfx_addr_ = 0, gfx_scroll_x_ = 0, gfx_scroll_y_ = 0, gfx_clip_x_ = 0, gfx_clip_y_ = 0;
  bool busy_ = false;
  bool reported_exec_ = false;
  std::vector<uint8_t> firmware_;
  uint32_t firmware_pos_ = 0;
  uint8_t firmware_port_ = 0;
  int firmware_version_ = -1;
};

}  // namespace ibara
