#include "limiter.h"

#include <algorithm>
#include <cmath>

namespace rg {
namespace {

constexpr double kLookAhead = 0.002;  // seconds
constexpr double kRelease = 0.1;      // the time constant the gain comes back with

}  // namespace

size_t Limiter::latency(int rate) { return std::max<size_t>(1, static_cast<size_t>(kLookAhead * rate)); }

void Limiter::reset(int channels, int rate) {
  channels_ = channels;
  rate_ = rate;
  look_ = latency(rate);
  at_ = 0;
  delay_.assign((look_ + 1) * static_cast<size_t>(channels), 0.0f);
  need_.assign(look_ + 1, 1.0);
  held_.assign(look_ + 1, 1.0);
  held_now_ = 1;
  sum_ = static_cast<double>(look_ + 1);
  release_ = 1 - std::exp(-1 / (kRelease * rate));
}

void Limiter::process(float *samples, size_t frames, int channels, int rate) {
  if (channels <= 0 || rate <= 0) return;
  if (channels != channels_ || rate != rate_) reset(channels, rate);
  const size_t n = look_ + 1, ch = static_cast<size_t>(channels);
  for (size_t f = 0; f < frames; ++f) {
    float *s = samples + f * ch;
    float peak = 0;
    for (size_t c = 0; c < ch; ++c) peak = std::max(peak, std::abs(s[c]));
    need_[at_] = peak > kCeiling ? static_cast<double>(kCeiling) / peak : 1.0;
    std::copy_n(s, ch, &delay_[at_ * ch]);
    // The lowest gain any frame in hand needs. Held, then let up slowly: at every step it is no higher than what the
    // frame going out now needs, all through that frame's stay here, so neither is the mean of the steps, which moves
    // in a straight line from one level to the next. (With nothing over the ceiling there is nothing to look for.)
    double low = 1;
    if (held_now_ < 1 || need_[at_] < 1) low = *std::min_element(need_.begin(), need_.end());
    held_now_ = low < held_now_ ? low : held_now_ + (low - held_now_) * release_;
    if (held_now_ > 1 - 1e-6 && low >= 1) held_now_ = 1;
    sum_ += held_now_ - held_[at_];
    held_[at_] = held_now_;
    at_ = (at_ + 1) % n;
    if (at_ == 0) {  // the running sum made exact again
      sum_ = 0;
      for (const double h : held_) sum_ += h;
    }
    const double gain = std::min(1.0, sum_ / static_cast<double>(n));
    least_ = std::min(least_, gain);
    for (size_t c = 0; c < ch; ++c) s[c] = static_cast<float>(delay_[at_ * ch + c] * gain);
  }
}

}  // namespace rg
