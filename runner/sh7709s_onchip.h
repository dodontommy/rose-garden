// license:BSD-3-Clause
// copyright-holders:R. Belmont
// The SH7709S's on-chip registers as MAME 0.289 maps them: the control area at 0xFFFFFE80-0xFFFFFFFF and the
// area-1 registers at 0x04000000-0x040001FF. Adapted from MAME's src/devices/cpu/sh/sh4.cpp (the sh3_base_device
// register maps and reset values), sh3comn.cpp and sh4comn.cpp (the handlers) and sh4tmu.cpp (the timer unit).
//
// The interrupt controller's registers (IPRA, IPRC, IRR0) and the exception registers (TRA, EXPEVT, INTEVT,
// INTEVT2) pass through to the CPU (sh3.h), which holds MAME's interrupt state. The timer unit (TMU) and the DMA
// controller keep their MAME timers as event times in CPU cycles; the machine fires them (Machine::run_frame) as
// MAME's scheduler does.
//
// Only the registers the game touches so far are modelled (docs/notes/findings.md, "The runner"); the rest of the
// two areas reads 0 and ignores writes, and the first accesses to them are reported on stderr.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>

#include "sh3.h"

namespace ibara {

class StateWriter;
class StateReader;

// The SH-3's I/O ports as the board wires them (MAME's AS_IO space of the CPU).
class Sh3Ports {
 public:
  virtual ~Sh3Ports() = default;
  // `port` is the letter, 'A' to 'L'.
  virtual uint8_t read_port(char port) = 0;
  virtual void write_port(char port, uint8_t data) = 0;
};

class Sh7709sOnChip {
 public:
  explicit Sh7709sOnChip(Sh3Ports &ports) : ports_(ports) { reset(); }

  // The CPU whose interrupt controller and clock the registers use. Set once, before the first access.
  void attach(Sh3 &cpu) { cpu_ = &cpu; }

  // True for the addresses the two register areas take on the CPU's bus.
  static bool claims(uint32_t address) {
    return address >= 0xfffd0000 || (address >= 0x04000000 && address < 0x04000200);
  }

  void reset();
  // `size` is 1, 2 or 4 bytes; big-endian like the rest of the bus.
  uint32_t read(uint32_t address, int size);
  void write(uint32_t address, int size, uint32_t data);

  // The on-chip timers MAME's scheduler fires: 0-2 the TMU channels' underflows (sh4_timer_callback), 3-6 the
  // DMA channels' ends (sh4_dmac_callback). timer_expiry gives the CPU cycle a timer fires at, if it is set.
  static constexpr int kTimerCount = 7;
  std::optional<uint64_t> timer_expiry(int timer) const {
    if (!timer_set_[timer]) return std::nullopt;
    return timer_expire_[timer];
  }
  void timer_fire(int timer);

  // Save states (state.h, machine_state.cpp).
  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  static constexpr size_t kPlainRegCount = 29;  // the table in sh7709s_onchip.cpp

  struct Tmu {
    uint8_t tocr = 0, tstr = 0;
    uint32_t tcor[3] = {}, tcnt[3] = {}, tcr[3] = {};
    uint32_t tcpr2 = 0;
  };
  struct Dmac {
    uint32_t sar[4] = {}, dar[4] = {}, dmatcr[4] = {}, chcr[4] = {};
    uint32_t dmaor = 0;
  };

  uint8_t read_byte(uint32_t address);
  void write_byte(uint32_t address, uint8_t data);
  bool handler_read(uint32_t address, uint8_t &out);
  bool handler_write(uint32_t address, int size, uint32_t data);
  void report(const char *what, uint32_t address);
  void set_timer(int timer, uint64_t when);

  uint32_t tmu_ticks(int which, uint32_t tcr) const;
  void tmu_recompute(int which, uint64_t now);
  void tmu_underflow(int which);
  void tstr_w(uint8_t data);
  void tcr_w(int which, uint32_t data, uint32_t mask);
  void tcnt_w(int which, uint32_t data, uint32_t mask);
  void dmac_check(int channel);
  void dma_transfer(int channel);
  void dma_end(int channel);
  void dmaor_w(uint32_t data, uint32_t mask);
  void ipra_w(uint32_t data, uint32_t mask);
  void iprc_w(uint32_t data, uint32_t mask);
  void irr0_w(uint32_t data, uint32_t mask);

  Sh3Ports &ports_;
  Sh3 *cpu_ = nullptr;
  uint32_t values_[kPlainRegCount] = {};
  uint16_t wtcnt_ = 0, wtcsr_ = 0;
  uint16_t ipra_ = 0, iprc_ = 0;
  uint8_t irr0_ = 0;
  Tmu tmu_;
  Dmac dmac_;
  bool timer_set_[kTimerCount] = {};  // the timer is not attotime::never
  uint64_t timer_expire_[kTimerCount] = {};
  bool missed_ = false;  // the access in progress touched a byte no modelled register holds
  std::set<uint32_t> reported_;
};

}  // namespace ibara
