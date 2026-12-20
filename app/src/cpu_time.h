// The CPU time the program has used, all its threads together (for the idle measurement in findings.md).
#pragma once

namespace rg {

// Seconds of CPU (user and kernel) the process has used since it began; 0 where it cannot be read.
double process_cpu_seconds();

}  // namespace rg
