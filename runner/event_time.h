// A time since power-on as the machine's scheduler keeps it: whole CPU cycles and the attoseconds past them.
// MAME's times are attoseconds; the CPU runs at 102.4 MHz, 9,765,625,000 attoseconds a cycle exactly, and its own
// time is always a whole number of cycles, so the events it waits for are kept in this form.
#pragma once
#include <cstdint>

namespace ibara {

constexpr uint64_t kAttosecondsPerCycle = 9'765'625'000;

struct When {
  uint64_t cycle = 0, frac = 0;  // frac < kAttosecondsPerCycle
  bool operator<(const When &o) const { return cycle != o.cycle ? cycle < o.cycle : frac < o.frac; }
  bool operator<=(const When &o) const { return !(o < *this); }

  // `cycle` plus a whole number of nanoseconds (attotime::from_nsec): 1 ns is 64/625 of a cycle.
  static When after_nanoseconds(uint64_t cycle, uint64_t ns) {
    constexpr uint64_t kAttosecondsPer625th = kAttosecondsPerCycle / 625;  // 15,625,000
    const uint64_t sixty_fourths = ns * 64;
    return {cycle + sixty_fourths / 625, (sixty_fourths % 625) * kAttosecondsPer625th};
  }
};

}  // namespace ibara
