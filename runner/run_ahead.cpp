#include "run_ahead.h"

#include <algorithm>
#include <chrono>

namespace ibara {
namespace {

uint64_t now_ns() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

}  // namespace

bool RunAhead::run(Machine &machine, int frames) {
  frames = std::clamp(frames, 1, kMaxFrames);
  const uint64_t t0 = now_ns();
  machine.sound();  // the frame's own samples, all made before the save
  try {
    machine.quick_save();
  } catch (const std::exception &) {  // out of memory for its copies
    machine.drop_quick_state();
    return false;
  }
  const uint64_t t1 = now_ns();
  machine.mute_watch(true);  // frames undone below: a watch (the rank story) sees each frame once, when really run
  for (int i = 0; i < frames; ++i) {
    const size_t before = machine.sound().size();
    machine.run_frame();
    const std::vector<int16_t> &kept = machine.sound();
    sounds_[i].assign(kept.begin() + static_cast<std::ptrdiff_t>(std::min(before, kept.size())), kept.end());
  }
  machine.mute_watch(false);
  frames_ = frames;
  screen_ = machine.screen();
  frame_ = machine.frame();
  const uint64_t t2 = now_ns();
  machine.quick_load();
  const uint64_t t3 = now_ns();
  last_ = {t1 - t0, t2 - t1, t3 - t2, t3 - t0};
  longest_ns_ = std::max(longest_ns_, last_.total_ns);
  ++runs_;
  return true;
}

}  // namespace ibara
