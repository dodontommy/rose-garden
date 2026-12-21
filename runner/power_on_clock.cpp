#include "power_on_clock.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace ibara {

std::string power_on_time(RtcTime &out) {
  using namespace std::chrono;
  char *text = nullptr;
  size_t length = 0;
#ifdef _WIN32
  if (_dupenv_s(&text, &length, "IBARA_CLOCK") != 0) text = nullptr;
  const std::string value = text ? text : "";
  std::free(text);
#else
  const char *env = std::getenv("IBARA_CLOCK");
  const std::string value = env ? env : "";
  (void)length;
#endif
  if (value.empty()) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    out = {local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_wday + 1,
           local.tm_hour, local.tm_min, local.tm_sec};
    return {};
  }
  int y = 0;
  unsigned mo = 0, d = 0, h = 0, mi = 0, s = 0;
  char tail = 0;
  if (std::sscanf(value.c_str(), "%4d-%2u-%2uT%2u:%2u:%2u%c", &y, &mo, &d, &h, &mi, &s, &tail) != 6 ||
      value.size() != 19)
    return "IBARA_CLOCK is not YYYY-MM-DDTHH:MM:SS: " + value;
  const year_month_day date{year{y}, month{mo}, day{d}};
  if (!date.ok() || h > 23 || mi > 59 || s > 59) return "IBARA_CLOCK is not a valid time: " + value;
  // MAME's day of week counts from 1 for Sunday (system_time weekday + 1).
  const unsigned weekday_from_sunday = weekday{sys_days{date}}.c_encoding();
  out = {y, static_cast<int>(mo), static_cast<int>(d), static_cast<int>(weekday_from_sunday) + 1,
         static_cast<int>(h), static_cast<int>(mi), static_cast<int>(s)};
  return {};
}

}  // namespace ibara
