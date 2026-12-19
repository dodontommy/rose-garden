// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// Adapted from MAME 0.289 src/mame/cave/cv1k.cpp (see cv1k_bus.h).
#include "cv1k_bus.h"

#include <cstdio>

namespace ibara {
namespace {

constexpr uint32_t kRomRegionSize = 0x400000;  // map(0x00000000, 0x003fffff).rom(): ibara_u4, then ROM_RELOAD

}  // namespace

Cv1kBus::Cv1kBus(const std::vector<uint8_t> &rom, std::vector<uint8_t> &ram)
    : rom_(rom), ram_(ram), onchip_(*this) {}

void Cv1kBus::report(const char *what, uint32_t address) {
  if (reported_.size() >= 32 || !reported_.insert(address).second) return;
  std::fprintf(stderr, "ibara-headless: %s at %08X is not modelled\n", what, address);
}

// The CPU's port map: only port E (bit 5 is the NAND's ready line, the rest read 1) is read by the game so far.
uint8_t Cv1kBus::read_port(char port) {
  if (port == 'E') {
    // flash_port_e_r: ((!m_nand->is_busy() ? 0x20 : 0x00)) | 0xdf. No NAND command has been given, so it is ready.
    return 0x20 | 0xdf;
  }
  const uint32_t bit = 1u << ((port - 'A') & 31);
  if (!(reported_ports_ & bit)) {
    reported_ports_ |= bit;
    std::fprintf(stderr, "ibara-headless: a read of SH-3 port %c is not modelled\n", port);
  }
  return 0;
}

uint32_t Cv1kBus::read_other(uint32_t address, int size) {
  if (Sh7709sOnChip::claims(address)) return onchip_.read(address, size);
  uint32_t v = 0;
  for (int i = 0; i < size; ++i) {
    const uint32_t a = address + static_cast<uint32_t>(i);
    uint8_t b = 0;
    if (a < kRomRegionSize)
      b = rom_[a % rom_.size()];
    else if (a - kRamBase < kRamSize)
      b = ram_[a - kRamBase];
    else
      report("a read", address);
    v = (v << 8) | b;
  }
  return v;
}

void Cv1kBus::write_other(uint32_t address, int size, uint32_t data) {
  if (Sh7709sOnChip::claims(address)) {
    onchip_.write(address, size, data);
    return;
  }
  for (int i = 0; i < size; ++i) {
    const uint32_t a = address + static_cast<uint32_t>(i);
    if (a < kRomRegionSize) continue;  // .nopw()
    if (a - kRamBase < kRamSize)
      ram_[a - kRamBase] = static_cast<uint8_t>(data >> (8 * (size - 1 - i)));
    else
      report("a write", address);
  }
}

// Not modelled yet: MAME's init_ibara puts an idle-loop read handler (speedup_r, spin_until_time) over work RAM
// 0x0C0022F0-0x0C0022F7; here those bytes read as plain RAM (docs/notes/findings.md, "The runner (milestone 1)").
uint8_t Cv1kBus::read8(uint32_t a) {
  if (a - kRamBase < kRamSize) return ram_[a - kRamBase];
  return static_cast<uint8_t>(read_other(a, 1));
}

uint16_t Cv1kBus::read16(uint32_t a) {
  if (a - kRamBase < kRamSize - 1) {
    const uint8_t *p = ram_.data() + (a - kRamBase);
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
  }
  if (a < kRomRegionSize - 1) {
    const uint8_t *p = rom_.data() + (a % rom_.size());
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
  }
  return static_cast<uint16_t>(read_other(a, 2));
}

uint32_t Cv1kBus::read32(uint32_t a) {
  if (a - kRamBase < kRamSize - 3) {
    const uint8_t *p = ram_.data() + (a - kRamBase);
    return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
  }
  return read_other(a, 4);
}

void Cv1kBus::write8(uint32_t a, uint8_t d) {
  if (a - kRamBase < kRamSize) {
    ram_[a - kRamBase] = d;
    return;
  }
  write_other(a, 1, d);
}

void Cv1kBus::write16(uint32_t a, uint16_t d) {
  if (a - kRamBase < kRamSize - 1) {
    uint8_t *p = ram_.data() + (a - kRamBase);
    p[0] = static_cast<uint8_t>(d >> 8);
    p[1] = static_cast<uint8_t>(d);
    return;
  }
  write_other(a, 2, d);
}

void Cv1kBus::write32(uint32_t a, uint32_t d) {
  if (a - kRamBase < kRamSize - 3) {
    uint8_t *p = ram_.data() + (a - kRamBase);
    p[0] = static_cast<uint8_t>(d >> 24);
    p[1] = static_cast<uint8_t>(d >> 16);
    p[2] = static_cast<uint8_t>(d >> 8);
    p[3] = static_cast<uint8_t>(d);
    return;
  }
  write_other(a, 4, d);
}

}  // namespace ibara
