// license:BSD-3-Clause
// copyright-holders:Angelo Salese, David Haywood
// Adapted from MAME 0.289 src/devices/machine/rtc9701.cpp (see rtc9701.h). The state machine follows MAME line for
// line; MAME's rtc9701_ prefixes are dropped.
#include "rtc9701.h"

namespace ibara {

// device_start (rtc_state CMD_WAIT), nvram_default (every EEPROM word 0xffff), and device_rtc_interface's
// set_current_time at machine start: set_time drops the century (rtc_feature_y2k is false), then
// rtc_clock_updated stores the time in BCD.
Rtc9701::Rtc9701(const RtcTime &now) {
  for (auto &word : data_) word = 0xffff;
  const int year = now.year % 100;
  rtc_.day = static_cast<uint8_t>(((now.day / 10) << 4) | ((now.day % 10) & 0xf));
  rtc_.month = static_cast<uint8_t>(((now.month / 10) << 4) | ((now.month % 10) & 0xf));
  rtc_.wday = static_cast<uint8_t>(1 << (now.day_of_week - 1));
  rtc_.year = static_cast<uint8_t>((((year % 100) / 10) << 4) | ((year % 10) & 0xf));
  rtc_.hour = static_cast<uint8_t>(((now.hour / 10) << 4) | ((now.hour % 10) & 0xf));
  rtc_.min = static_cast<uint8_t>(((now.minute / 10) << 4) | ((now.minute % 10) & 0xf));
  rtc_.sec = static_cast<uint8_t>(((now.second / 10) << 4) | ((now.second % 10) & 0xf));
}

// timer_callback, every second from power-on.
void Rtc9701::tick() {
  static constexpr uint8_t dpm[12] = {0x31, 0x28, 0x31, 0x30, 0x31, 0x30, 0x31, 0x31, 0x30, 0x31, 0x30, 0x31};

  rtc_.sec++;

  if ((rtc_.sec & 0x0f) >= 0x0a) { rtc_.sec += 0x10; rtc_.sec &= 0xf0; }
  if ((rtc_.sec & 0xf0) >= 0x60) { rtc_.min++; rtc_.sec = 0; }
  if ((rtc_.min & 0x0f) >= 0x0a) { rtc_.min += 0x10; rtc_.min &= 0xf0; }
  if ((rtc_.min & 0xf0) >= 0x60) { rtc_.hour++; rtc_.min = 0; }
  if ((rtc_.hour & 0x0f) >= 0x0a) { rtc_.hour += 0x10; rtc_.hour &= 0xf0; }
  if ((rtc_.hour & 0xff) >= 0x24) { rtc_.day++; rtc_.wday <<= 1; rtc_.hour = 0; }
  if (rtc_.wday & 0x80) { rtc_.wday = 1; }
  if ((rtc_.day & 0x0f) >= 0x0a) { rtc_.day += 0x10; rtc_.day &= 0xf0; }

  // TODO (MAME): crude leap year support
  const int dpm_count = (rtc_.month & 0xf) + (((rtc_.month & 0x10) >> 4) * 10) - 1;

  if (((rtc_.year % 4) == 0) && rtc_.month == 2) {
    if ((rtc_.day & 0xff) >= dpm[dpm_count] + 1 + 1) { rtc_.month++; rtc_.day = 0x01; }
  } else if ((rtc_.day & 0xff) >= dpm[dpm_count] + 1) {
    rtc_.month++;
    rtc_.day = 0x01;
  }
  if ((rtc_.month & 0x0f) >= 0x0a) { rtc_.month = 0x10; }
  if (rtc_.month >= 0x13) { rtc_.year++; rtc_.month = 1; }
  if ((rtc_.year & 0x0f) >= 0x0a) { rtc_.year += 0x10; rtc_.year &= 0xf0; }
  if ((rtc_.year & 0xf0) >= 0xa0) { rtc_.year = 0; }  // 2000-2099 possible timeframe
}

uint8_t Rtc9701::rtc_read(uint8_t offset) const {
  switch (offset) {
    case 0: return rtc_.sec;
    case 1: return rtc_.min;
    case 2: return rtc_.hour;
    case 3: return rtc_.wday;  // untested (MAME)
    case 4: return rtc_.day;
    case 5: return rtc_.month;
    case 6: return static_cast<uint8_t>(rtc_.year & 0xff);
    case 7: return 0x20;
    default: return 0;
  }
}

void Rtc9701::rtc_write(uint8_t offset, uint8_t data) {
  switch (offset) {
    case 0: rtc_.sec = data; break;
    case 1: rtc_.min = data; break;
    case 2: rtc_.hour = data; break;
    case 3: rtc_.wday = data; break;  // untested (MAME)
    case 4: rtc_.day = data; break;
    case 5: rtc_.month = data; break;
    case 6: rtc_.year = data; break;
    default: break;  // 7: NOP
  }
}

void Rtc9701::write_bit(int state) { latch_ = state; }

// GUESS: once all data bits are clocked out, data_pos is 0 and MAME shifts by -1, which C++ leaves undefined; an
// x86 build of MAME shifts by the count's low 5 bits, so 31 here (the bit reads 0).
int Rtc9701::read_bit() const {
  if (state_ == State::RTC_READ || state_ == State::EEPROM_READ)
    return (int{current_data_} >> ((data_pos_ - 1) & 31)) & 1;
  return 0;
}

void Rtc9701::set_cs_line(int state) {
  reset_line_ = state;
  if (reset_line_ != 0) {
    state_ = State::CMD_WAIT;
    cmd_stream_pos_ = 0;
    current_cmd_ = 0;
    address_pos_ = 0;
    current_address_ = 0;
    current_data_ = 0;
    data_pos_ = 0;
  }
}

void Rtc9701::set_clock_line(int state) {
  if (reset_line_ != 0 || state != 1) return;

  switch (state_) {
    case State::CMD_WAIT:
      current_cmd_ = (current_cmd_ << 1) | (latch_ & 1);
      cmd_stream_pos_++;
      if (cmd_stream_pos_ == 4) {
        cmd_stream_pos_ = 0;
        if (current_cmd_ == 0x00) {  // 0000: write RTC
          state_ = State::RTC_WRITE;
          address_pos_ = 0;
          current_address_ = 0;
          data_pos_ = 0;
          current_data_ = 0;
        } else if (current_cmd_ == 0x02) {  // 0010: write EEPROM
          state_ = State::EEPROM_WRITE;
          address_pos_ = 0;
          current_address_ = 0;
          data_pos_ = 0;
          current_data_ = 0;
        } else if (current_cmd_ == 0x06) {  // 0110: write enable
          state_ = State::AFTER_WRITE_ENABLE;
        } else if (current_cmd_ == 0x08) {  // 1000: read RTC
          state_ = State::RTC_READ;
          address_pos_ = 0;
          current_address_ = 0;
          data_pos_ = 0;
          current_data_ = 0;
        } else if (current_cmd_ == 0x0a) {  // 1010: read EEPROM
          state_ = State::EEPROM_READ;
          address_pos_ = 0;
          current_address_ = 0;
          data_pos_ = 0;
          current_data_ = 0;
        }
        current_cmd_ = 0;
      }
      break;

    case State::AFTER_WRITE_ENABLE:
      cmd_stream_pos_++;
      if (cmd_stream_pos_ == 12) {
        cmd_stream_pos_ = 0;
        state_ = State::CMD_WAIT;
      }
      break;

    case State::RTC_WRITE:
      cmd_stream_pos_++;
      if (cmd_stream_pos_ <= 4) {
        address_pos_++;
        current_address_ = (current_address_ << 1) | (latch_ & 1);
      }
      if (cmd_stream_pos_ > 4) {
        data_pos_++;
        current_data_ = static_cast<uint16_t>((current_data_ << 1) | (latch_ & 1));
      }
      if (cmd_stream_pos_ == 12) {
        cmd_stream_pos_ = 0;
        rtc_write(static_cast<uint8_t>(current_address_), static_cast<uint8_t>(current_data_));
        state_ = State::CMD_WAIT;
      }
      break;

    case State::EEPROM_READ:
      cmd_stream_pos_++;
      if (cmd_stream_pos_ <= 12) {
        address_pos_++;
        current_address_ = (current_address_ << 1) | (latch_ & 1);
        if (cmd_stream_pos_ == 12) {
          current_data_ = data_[(current_address_ >> 1) & 0xff];
          data_pos_ = 16;
        }
      }
      if (cmd_stream_pos_ > 12) data_pos_--;
      if (cmd_stream_pos_ == 28) cmd_stream_pos_ = 0;  // MAME stays in EEPROM_READ
      break;

    case State::EEPROM_WRITE:
      cmd_stream_pos_++;
      if (cmd_stream_pos_ <= 12) {
        address_pos_++;
        current_address_ = (current_address_ << 1) | (latch_ & 1);
      }
      if (cmd_stream_pos_ > 12) {
        data_pos_++;
        current_data_ = static_cast<uint16_t>((current_data_ << 1) | (latch_ & 1));
      }
      if (cmd_stream_pos_ == 28) {
        cmd_stream_pos_ = 0;
        data_[(current_address_ >> 1) & 0xff] = current_data_;
        state_ = State::CMD_WAIT;
      }
      break;

    case State::RTC_READ:
      cmd_stream_pos_++;
      if (cmd_stream_pos_ <= 4) {
        address_pos_++;
        current_address_ = (current_address_ << 1) | (latch_ & 1);
        if (cmd_stream_pos_ == 4) {
          current_data_ = rtc_read(static_cast<uint8_t>(current_address_));
          data_pos_ = 8;
        }
      }
      if (cmd_stream_pos_ > 4) data_pos_--;
      if (cmd_stream_pos_ == 12) cmd_stream_pos_ = 0;  // MAME stays in RTC_READ
      break;
  }
}

}  // namespace ibara
