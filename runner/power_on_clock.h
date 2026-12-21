// The time the clock chip holds at power-on, shared by the headless runner and the program the player runs.
#pragma once
#include <string>

#include "rtc9701.h"

namespace ibara {

// IBARA_CLOCK (`YYYY-MM-DDTHH:MM:SS`, local time), else the PC's local time, as MAME gives the chip the machine's
// base time (docs/spec/trace-format.md). Returns an error message, or an empty string with `out` filled.
std::string power_on_time(RtcTime &out);

}  // namespace ibara
