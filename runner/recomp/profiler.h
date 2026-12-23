// ibara-recomp-check --profile: a sampling profiler for the speed runs (Windows only; elsewhere it records nothing).
// A thread stops the playing thread every millisecond and notes where it was: in machine code made by the recompiler,
// in a function called from such code, or elsewhere, and the function (by the build's debug symbols). The report
// sorts the samples into the parts of a frame (blocks, their calls out, the engine between blocks, the interpreter,
// the cache model, the blitter, the sound chip, the bus and devices, ...).
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace ibara::recomp {

class Profiler {
 public:
  Profiler();
  ~Profiler();
  // Samples the calling thread until stop().
  void start();
  void stop();
  // The samples as text: the parts, then the busiest functions. Clears them.
  std::string report(const std::string &title);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace ibara::recomp
