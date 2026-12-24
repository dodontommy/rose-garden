// Run-ahead (the program's Settings > Game, and ibara-headless --run-ahead): after each frame the board really runs,
// it runs one or two frames more with the buttons held now, keeps the last one's picture and sound, and goes back
// (Machine::quick_save, quick_load). What the player sees and hears is then that many frames sooner, so the game's
// own delay before it answers a press is that much shorter; what the board computes, frame by frame, is unchanged.
// Where the buttons change, the frames run ahead guessed them held: the next frame's run-ahead uses the new ones.
#pragma once
#include <cstdint>
#include <vector>

#include "machine.h"

namespace ibara {

class RunAhead {
 public:
  static constexpr int kMaxFrames = 2;

  // Call after machine.run_frame(): runs `frames` (1 to kMaxFrames) frames ahead with the buttons as they are, keeps
  // the last one's picture (screen()) and each one's sound (sound(), when the machine keeps its sound), and puts the
  // machine back as it was, its kept sound too. Returns false, the machine unchanged, when it cannot (no memory for
  // the quick state).
  bool run(Machine &machine, int frames);
  // The picture of the last frame run ahead, as Machine::screen() gives it.
  const std::vector<uint32_t> &screen() const { return screen_; }
  // The sound of frame `i` (0: the first) run ahead, as take_sound would give it. One frame heard for each frame
  // really run, the last run ahead: a player that runs two frames between two pictures hears the last two.
  const std::vector<int16_t> &sound(int i) const { return sounds_[static_cast<size_t>(i)]; }
  int frames() const { return frames_; }
  // The frame number the picture is of.
  uint64_t frame() const { return frame_; }

  // The time each part of the last run() took, in nanoseconds, and the longest run() since reset_times().
  struct Times {
    uint64_t save_ns = 0, frames_ns = 0, load_ns = 0, total_ns = 0;
  };
  const Times &last() const { return last_; }
  uint64_t longest_ns() const { return longest_ns_; }
  uint64_t runs() const { return runs_; }
  void reset_times() { longest_ns_ = 0, runs_ = 0; }

 private:
  std::vector<uint32_t> screen_;
  std::vector<int16_t> sounds_[kMaxFrames];
  int frames_ = 0;
  uint64_t frame_ = 0;
  Times last_;
  uint64_t longest_ns_ = 0, runs_ = 0;
};

}  // namespace ibara
