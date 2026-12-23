// The last stage of the program's sound: a peak limiter over the finished mix, at the device's own rate
// (docs/notes/findings.md, "The sound's level"). The games are amplified so that their loudest passages reach nearly
// full scale; what would pass it (a game turned up past 100%, a menu sound over a loud passage) is turned down just
// enough, smoothly: the gain begins to fall 2 ms before the peak arrives, so no wave is ever cut off, and comes back
// over about a tenth of a second. Below the ceiling it changes nothing but the 2 ms.
#pragma once
#include <cstddef>
#include <vector>

namespace rg {

class Limiter {
 public:
  static constexpr float kCeiling = 0.97f;  // the highest sample it lets out: 0.26 dB under full scale

  // Limits `frames` frames of `channels` interleaved samples in place, at `rate` Hz. A change of rate or channels
  // (another device took over) starts it afresh.
  void process(float *samples, size_t frames, int channels, int rate);
  // The frames a sound comes out later than it went in, at `rate` (its look ahead).
  static size_t latency(int rate);
  // The most it has turned a sample down so far, as a gain (1: not at all).
  double least_gain() const { return least_; }

 private:
  void reset(int channels, int rate);
  int channels_ = 0, rate_ = 0;
  size_t look_ = 0;            // frames it looks ahead
  size_t at_ = 0;              // the ring's place, the same in all three
  std::vector<float> delay_;   // the last `look_` frames, not yet let out
  std::vector<double> need_;   // the gain each of the last look_ + 1 frames needs to stay under the ceiling
  std::vector<double> held_;   // the lowest of those at each step, let back up slowly; their mean is the gain
  double held_now_ = 1, sum_ = 0, release_ = 0;
  double least_ = 1;
};

}  // namespace rg
