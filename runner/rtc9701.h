// license:BSD-3-Clause
// copyright-holders:Angelo Salese, David Haywood
// The Epson RTC-9701-JE serial clock + EEPROM as MAME 0.289 models it. Adapted from MAME's
// src/devices/machine/rtc9701.cpp and rtc9701.h, with the time setting of src/emu/dirtc.cpp.
//
// The CPU drives it through three lines (data in, clock, chip select) and reads one data bit back; the board's
// wiring of those lines is in cv1k_bus.cpp. MAME's chip counts one second at a time from a 1 Hz timer started at
// power-on (Rtc9701::tick).
#pragma once
#include <cstdint>

namespace ibara {

class StateWriter;
class StateReader;

// A calendar time as MAME's device_rtc_interface hands it to the chip: full year, month 1-12, day 1-31,
// day of week 1-7 with Sunday 1, hour 0-23, minute, second.
struct RtcTime {
  int year = 2000, month = 1, day = 1, day_of_week = 7, hour = 0, minute = 0, second = 0;
};

class Rtc9701 {
 public:
  static constexpr int kEepromWords = 0x100;

  // Power-on: the clock at `now`, factory-fresh EEPROM (every word 0xFFFF, nvram_default).
  explicit Rtc9701(const RtcTime &now);

  // The EEPROM's 256 words. MAME keeps them as NVRAM: nvram_write writes these 0x200 bytes as they lie in memory
  // (little-endian words on x86), and nvram_read reads them back in place of nvram_default before the machine runs.
  const uint16_t *eeprom() const { return data_; }
  void set_eeprom(const uint16_t (&words)[kEepromWords]) {
    for (int i = 0; i < kEepromWords; ++i) data_[i] = words[i];
  }

  void write_bit(int state);
  int read_bit() const;
  void set_cs_line(int state);
  void set_clock_line(int state);

  // timer_callback: one second has passed.
  void tick();

  // Save states (state.h, machine_state.cpp).
  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  enum class State : uint8_t { CMD_WAIT, RTC_READ, RTC_WRITE, EEPROM_READ, EEPROM_WRITE, AFTER_WRITE_ENABLE };

  struct Regs {
    uint8_t sec, min, hour, day, wday, month, year;
  };

  uint8_t rtc_read(uint8_t offset) const;
  void rtc_write(uint8_t offset, uint8_t data);

  int latch_ = 0;
  int reset_line_ = 0;  // CLEAR_LINE
  State state_ = State::CMD_WAIT;
  int cmd_stream_pos_ = 0;
  int current_cmd_ = 0;
  int address_pos_ = 0;
  int current_address_ = 0;
  uint16_t current_data_ = 0;
  int data_pos_ = 0;
  uint16_t data_[kEepromWords];
  Regs rtc_{};
};

}  // namespace ibara
