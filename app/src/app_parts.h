// What the program's files (app*.cpp) share of their own: a warning said, a pattern filled in. Only they include it.
#pragma once
#include <string>

#include "run_log.h"

namespace rg::app_parts {

inline void warn(const std::string &s) { runlog::warn(s); }

// `pattern` with its %s replaced by `arg`.
inline std::string fmt_one(const char *pattern, const std::string &arg) {
  std::string out = pattern;
  if (const size_t at = out.find("%s"); at != std::string::npos) out.replace(at, 2, arg);
  return out;
}

}  // namespace rg::app_parts
