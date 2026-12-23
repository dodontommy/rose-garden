// The CPU time the program has used, all its threads together (for the idle measurement in findings.md), and the
// calling thread's alone (the self-test's clock for a start, app_selftest.cpp).
#pragma once

namespace rg {

// Seconds of CPU (user and kernel) the process has used since it began; 0 where it cannot be read.
double process_cpu_seconds();

// Seconds of CPU (user and kernel) the calling thread has used since it began; 0 where it cannot be read.
double thread_cpu_seconds();

}  // namespace rg
