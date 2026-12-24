// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// What the CV1000's SH-3 sees on its bus, as MAME 0.289's cv1k_map and port_map lay it out. Adapted from MAME's
// src/mame/cave/cv1k.cpp.
//
// Program ROM (u4, 2 MB, loaded twice into a 4 MB region) at 0, 8 MB of work RAM at 0x0C000000, the CPU's on-chip
// registers, the clock/EEPROM chip at 0x10C00000, the blitter's registers at 0x18000000 and its FPGA port on port J,
// the NAND at 0x10000000 with its ready line on port E, the input ports, and the 16 MB at 0xF0000000 MAME maps as
// RAM, with the game's idle-loop speedup over 8 bytes of work RAM (game.h; Ibara's 0x0C0022F0-0x0C0022F7), and the
// YMZ770 sound chip (write-only) at 0x10400000. Unmapped reads give 0 (MAME's value for unmapped space) and are
// reported on stderr.
#pragma once
#include <array>
#include <cstdint>
#include <set>
#include <vector>

#include "cv1k_blitter.h"
#include "game.h"
#include "nand_flash.h"
#include "rtc9701.h"
#include "sh3.h"
#include "sh7709s_onchip.h"
#include "ymz770.h"

namespace ibara {

class Cv1kBus final : public Sh3Bus, private Sh3Ports {
 public:
  static constexpr uint32_t kRamBase = 0x0C000000;
  static constexpr uint32_t kRamSize = 0x800000;

  // `game` the game it runs (its idle-loop speedup), `rom` its u4 as the SH-3 sees it (big-endian), `ram` the work
  // RAM in address order, `nand` the u2 image the NAND reads and writes, `sound` the sound chip's ROM region (u23
  // then u24), `clock` the time the clock chip holds at power-on.
  Cv1kBus(const Game &game, const std::vector<uint8_t> &rom, std::vector<uint8_t> &ram, std::vector<uint8_t> &nand,
          const std::vector<uint8_t> &sound, const RtcTime &clock);

  // The CPU on this bus, whose PC the idle-loop speedup looks at and whose clock the devices' timers use. Set once,
  // before the first access.
  void attach(Sh3 &cpu);
  void reset();

  uint8_t read8(uint32_t address) override;
  uint16_t read16(uint32_t address) override;
  uint32_t read32(uint32_t address) override;
  void write8(uint32_t address, uint8_t data) override;
  void write16(uint32_t address, uint16_t data) override;
  void write32(uint32_t address, uint32_t data) override;
  // Work RAM. (Under the recompiler, whose timing alone asks, the SH7709S's own handlers cover 0xF0000000.)
  bool writable(uint32_t address) const override;

  // The input ports as the game reads them: 1 for a button that is up.
  void set_inputs(uint8_t port_c, uint8_t port_d, uint8_t port_l) {
    port_c_ = port_c;
    port_d_ = port_d;
    port_l_ = port_l;
  }
  // The ports as set last: C, D, L.
  std::array<uint8_t, 3> inputs() const { return {port_c_, port_d_, port_l_}; }

  Sh7709sOnChip &onchip() { return onchip_; }
  Rtc9701 &rtc() { return rtc_; }
  Cv1kBlitter &blitter() { return blitter_; }
  Ymz770 &sound() { return sound_; }
  // The index of the sound chip's stream sample that the CPU time `cycle` falls in.
  static uint64_t sound_sample_at(uint64_t cycle);

  // One flag per kRamPage bytes of work RAM, set when anything on the bus writes there; whoever hashes the RAM clears
  // them (Machine::ram_crc). Set them all after changing work RAM from outside the bus.
  std::vector<uint8_t> &ram_written() { return ram_written_; }
  // The 16 MB at 0xF0000000, and a flag per kRamPage bytes of it, set when the bus writes there (Machine::quick_save
  // clears them).
  std::vector<uint8_t> &cache_ram() { return cache_ram_; }
  std::vector<uint8_t> &cache_written() { return cache_written_; }

  // A read of all of work RAM through the CPU's address space while the CPU is not running, at scheduler time
  // `now`, as a Lua script's read_range does: its only effect is that of reading the idle-loop speedup's 8 bytes
  // (speedup_r).
  void read_work_ram_outside_cpu(When now);

  // Save states (state.h, machine_state.cpp): the 16 MB at 0xF0000000, the ports and lines, and every device.
  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  void speedup(When now);
  bool cache_array(uint32_t address) const;
  uint8_t read_port(char port) override;
  void write_port(char port, uint8_t data) override;
  uint32_t read_other(uint32_t address, int size);
  void write_other(uint32_t address, int size, uint32_t data);
  uint8_t read_device_byte(uint32_t address);
  void write_device_byte(uint32_t address, uint8_t data);
  void eeprom_out_w(uint8_t data);
  void report(const char *what, uint32_t address);

  const uint32_t idle_ram_;  // 0x0C000000 + the game's idle RAM offset
  const uint32_t idle_pc_;
  const std::vector<uint8_t> &rom_;
  std::vector<uint8_t> &ram_;
  Sh3 *cpu_ = nullptr;
  std::vector<uint8_t> cache_ram_;  // map(0xf0000000, 0xf0ffffff).ram()
  Sh7709sOnChip onchip_;
  Rtc9701 rtc_;
  NandFlash nand_;
  Cv1kBlitter blitter_;
  Ymz770 sound_;
  // The EEPROMOUT port's three output lines as MAME's ioport last passed them to the chip (data, clock, chip
  // select); a line's handler runs only when its value changes.
  int eeprom_lines_[3] = {0, 0, 1};
  uint8_t port_c_ = 0xff, port_d_ = 0xff, port_l_ = 0xff;
  std::set<uint32_t> reported_;
  uint32_t reported_ports_ = 0;
  std::vector<uint8_t> ram_written_;
  std::vector<uint8_t> cache_written_;
};

}  // namespace ibara
