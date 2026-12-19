// license:BSD-3-Clause
// copyright-holders:R. Belmont
// Adapted from MAME 0.289 src/devices/cpu/sh/sh4.cpp and sh3comn.cpp (see sh7709s_onchip.h).
#include "sh7709s_onchip.h"

#include <cstdio>
#include <iterator>

namespace ibara {
namespace {

// Registers whose MAME handlers only keep what is written (COMBINE_DATA) and give it back, with the values
// sh3_base_device::device_start and device_reset give them. Address, size in bytes, value at reset.
struct PlainReg {
  uint32_t address;
  uint8_t size;
  uint16_t reset;
};

constexpr PlainReg kPlainRegs[] = {
    // CPG
    {0xffffff80, 2, 0x0102},  // FRQCR
    // BSC
    {0xffffff60, 2, 0x0000},  // BCR1
    {0xffffff62, 2, 0x3ff0},  // BCR2
    {0xffffff64, 2, 0x3ff3},  // WCR1
    {0xffffff66, 2, 0xffff},  // WCR2
    {0xffffff68, 2, 0x0000},  // MCR
    {0xffffff6c, 2, 0x0000},  // PCR
    {0xffffff6e, 2, 0x0000},  // RTCSR
    {0xffffff70, 2, 0x0000},  // RTCNT
    {0xffffff72, 2, 0x0000},  // RTCOR
    {0xffffff74, 2, 0x0000},  // RFCR
    // INTC
    {0xfffffee0, 2, 0x0000},  // ICR0
    {0xfffffee4, 2, 0x0000},  // IPRB
    {0x04000010, 2, 0x0000},  // ICR1
    // PORT control
    {0x04000100, 2, 0x0000},  // PACR
    {0x04000102, 2, 0x0000},  // PBCR
    {0x04000104, 2, 0xaaaa},  // PCCR
    {0x04000106, 2, 0xaa8a},  // PDCR
    {0x04000108, 2, 0xaaaa},  // PECR
    {0x0400010a, 2, 0xaaaa},  // PFCR
    {0x0400010c, 2, 0xaaaa},  // PGCR
    {0x0400010e, 2, 0xaaaa},  // PHCR
    {0x04000110, 2, 0x0000},  // PJCR
    {0x04000112, 2, 0x0000},  // PKCR
    {0x04000114, 2, 0x0000},  // PLCR
    {0x04000116, 2, 0xa888},  // SCPCR
};

constexpr uint32_t kWtcnt = 0xffffff84;  // read as a byte at 84, written as a word at 84-85
constexpr uint32_t kWtcsr = 0xffffff86;  // read as a byte at 86, written as a word at 86-87
constexpr uint32_t kPedr = 0x04000128;   // port E data: reads the port, keeps what is written
constexpr uint32_t kSdmrFirst = 0xfffd0000, kSdmrLast = 0xffffeffe;  // SDRAM mode: the address is the data

static_assert(std::size(kPlainRegs) == 26, "kPlainRegCount in sh7709s_onchip.h");

}  // namespace

void Sh7709sOnChip::reset() {
  for (size_t i = 0; i < std::size(kPlainRegs); ++i) values_[i] = kPlainRegs[i].reset;
  wtcnt_ = 0;
  wtcsr_ = 0;
}

void Sh7709sOnChip::report(const char *what, uint32_t address) {
  if (reported_.size() >= 32 || !reported_.insert(address).second) return;
  std::fprintf(stderr, "ibara-headless: %s of on-chip register %08X is not modelled\n", what, address);
}

uint8_t Sh7709sOnChip::read_byte(uint32_t a) {
  for (size_t i = 0; i < std::size(kPlainRegs); ++i) {
    const PlainReg &r = kPlainRegs[i];
    if (a >= r.address && a < r.address + r.size)
      return static_cast<uint8_t>(values_[i] >> (8 * (r.address + r.size - 1 - a)));
  }
  if (a == kWtcnt) return static_cast<uint8_t>(wtcnt_);
  if (a == kWtcsr) return static_cast<uint8_t>(wtcsr_);
  if (a == kPedr) return ports_.read_port('E');  // pedr_r: m_io->read_qword(SH3_PORT_E)
  if (a >= kSdmrFirst && a <= kSdmrLast) return 0;  // sdmr_r
  missed_ = true;
  return 0;
}

void Sh7709sOnChip::write_byte(uint32_t a, uint8_t data) {
  for (size_t i = 0; i < std::size(kPlainRegs); ++i) {
    const PlainReg &r = kPlainRegs[i];
    if (a >= r.address && a < r.address + r.size) {
      const int shift = 8 * static_cast<int>(r.address + r.size - 1 - a);
      values_[i] = static_cast<uint16_t>((values_[i] & ~(0xff << shift)) | (data << shift));
      return;
    }
  }
  // pedr_w keeps the value and writes port E, which the board leaves unconnected for writes.
  if (a == kPedr) return;
  if (a >= kSdmrFirst && a <= kSdmrLast) return;  // sdmr_w only logs
  missed_ = true;
}

uint32_t Sh7709sOnChip::read(uint32_t address, int size) {
  missed_ = false;
  uint32_t v = 0;
  for (int i = 0; i < size; ++i) v = (v << 8) | read_byte(address + static_cast<uint32_t>(i));
  if (missed_) report("a read", address);
  return v;
}

void Sh7709sOnChip::write(uint32_t address, int size, uint32_t data) {
  missed_ = false;
  for (int i = 0; i < size; ++i) {
    const uint32_t a = address + static_cast<uint32_t>(i);
    const uint8_t byte = static_cast<uint8_t>(data >> (8 * (size - 1 - i)));
    // wtcnt_w and wtcsr_w are word handlers that only take a write whose high byte is the key (0x5A, 0xA5).
    if (a == kWtcnt || a == kWtcnt + 1 || a == kWtcsr || a == kWtcsr + 1) {
      const uint32_t base = a & ~1u;
      if (a != base && i > 0) continue;  // the low byte was handled with its high byte
      uint16_t word = 0, mask = 0;
      for (int j = 0; j < 2; ++j) {
        const int k = static_cast<int>(base + static_cast<uint32_t>(j) - address);
        if (k < 0 || k >= size) continue;
        const int shift = 8 * (1 - j);
        word = static_cast<uint16_t>(word | (static_cast<uint8_t>(data >> (8 * (size - 1 - k))) << shift));
        mask = static_cast<uint16_t>(mask | (0xff << shift));
      }
      uint16_t &reg = base == kWtcnt ? wtcnt_ : wtcsr_;
      const uint16_t key = base == kWtcnt ? 0x5a00 : 0xa500;
      if ((word & 0xff00) == key) reg = static_cast<uint16_t>((reg & ~mask) | (word & mask));
      continue;
    }
    write_byte(a, byte);
  }
  if (missed_) report("a write", address);
}

}  // namespace ibara
