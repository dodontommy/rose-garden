// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// What the CV1000's SH-3 sees on its bus, as MAME 0.289's cv1k_map and port_map lay it out. Adapted from MAME's
// src/mame/cave/cv1k.cpp.
//
// Program ROM (ibara_u4, 2 MB, loaded twice into a 4 MB region) at 0, 8 MB of work RAM at 0x0C000000, the CPU's
// on-chip registers. The NAND, sound chip, clock/EEPROM chip, blitter and the cache area at 0xF0000000 are not
// modelled yet: reads give 0 (MAME's value for unmapped space) and writes are dropped, and the first accesses are
// reported on stderr.
#pragma once
#include <cstdint>
#include <set>
#include <vector>

#include "sh3.h"
#include "sh7709s_onchip.h"

namespace ibara {

class Cv1kBus final : public Sh3Bus, private Sh3Ports {
 public:
  static constexpr uint32_t kRamBase = 0x0C000000;
  static constexpr uint32_t kRamSize = 0x800000;

  // `rom` is ibara_u4 as the SH-3 sees it (big-endian), `ram` the work RAM in address order.
  Cv1kBus(const std::vector<uint8_t> &rom, std::vector<uint8_t> &ram);

  void reset() { onchip_.reset(); }

  uint8_t read8(uint32_t address) override;
  uint16_t read16(uint32_t address) override;
  uint32_t read32(uint32_t address) override;
  void write8(uint32_t address, uint8_t data) override;
  void write16(uint32_t address, uint16_t data) override;
  void write32(uint32_t address, uint32_t data) override;

 private:
  uint8_t read_port(char port) override;
  uint32_t read_other(uint32_t address, int size);
  void write_other(uint32_t address, int size, uint32_t data);
  void report(const char *what, uint32_t address);

  const std::vector<uint8_t> &rom_;
  std::vector<uint8_t> &ram_;
  Sh7709sOnChip onchip_;
  std::set<uint32_t> reported_;
  uint32_t reported_ports_ = 0;
};

}  // namespace ibara
