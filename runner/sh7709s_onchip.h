// license:BSD-3-Clause
// copyright-holders:R. Belmont
// The SH7709S's on-chip registers as MAME 0.289 maps them: the control area at 0xFFFFFE80-0xFFFFFFFF and the
// area-1 registers at 0x04000000-0x040001FF. Adapted from MAME's src/devices/cpu/sh/sh4.cpp (the sh3_base_device
// register maps and reset values) and sh3comn.cpp (the handlers).
//
// Only the registers the game touches so far are modelled (docs/notes/findings.md, "The runner"); the rest of the
// two areas reads 0 and ignores writes, and the first accesses to them are reported on stderr.
#pragma once
#include <cstddef>
#include <cstdint>
#include <set>

namespace ibara {

// The SH-3's I/O ports as the board wires them (MAME's AS_IO space of the CPU).
class Sh3Ports {
 public:
  virtual ~Sh3Ports() = default;
  // `port` is the letter, 'A' to 'L'.
  virtual uint8_t read_port(char port) = 0;
};

class Sh7709sOnChip {
 public:
  explicit Sh7709sOnChip(Sh3Ports &ports) : ports_(ports) { reset(); }

  // True for the addresses the two register areas take on the CPU's bus.
  static bool claims(uint32_t address) {
    return address >= 0xfffd0000 || (address >= 0x04000000 && address < 0x04000200);
  }

  void reset();
  // `size` is 1, 2 or 4 bytes; big-endian like the rest of the bus.
  uint32_t read(uint32_t address, int size);
  void write(uint32_t address, int size, uint32_t data);

 private:
  static constexpr size_t kPlainRegCount = 26;  // the table in sh7709s_onchip.cpp

  uint8_t read_byte(uint32_t address);
  void write_byte(uint32_t address, uint8_t data);
  void report(const char *what, uint32_t address);

  Sh3Ports &ports_;
  uint16_t values_[kPlainRegCount] = {};
  uint16_t wtcnt_ = 0, wtcsr_ = 0;
  bool missed_ = false;  // the access in progress touched a byte no modelled register holds
  std::set<uint32_t> reported_;
};

}  // namespace ibara
