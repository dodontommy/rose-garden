// The clips' board in the background (clip_shadow.h).
#include "clip_shadow.h"

#include <chrono>
#include <exception>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread.h>
#include <sys/qos.h>
#else
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "machine_engine.h"
#include "run_log.h"

namespace rg {

namespace {

// Below every normal thread, as the clip engine's worker (clip.cpp): the game the player plays comes first.
void lower_this_thread() {
#ifdef _WIN32
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
#elif defined(__APPLE__)
  pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#else
  setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 15);
#endif
}

}  // namespace

void ClipShadow::start(Start s) {
  stop();
  lost_ = false;
  at_ = s.frame;
  save_us_ = 0;
  made_ = 0;
  next_ = s.frame + 1;
  {
    std::lock_guard<std::mutex> l(mutex_);
    stop_ = false;
    frames_.clear();
    kept_.clear();
    if (s.state) kept_.push_back({s.frame, s.state});
  }
  thread_ = std::thread([this, s = std::move(s)]() mutable { work(std::move(s)); });
}

void ClipShadow::ran(uint64_t frame, uint32_t buttons, std::vector<ReplayPoke> pokes, bool check, uint32_t picture_crc) {
  if (!running() || lost_.load()) return;
  if (frame != next_) {
    lose("the player's board ran frame " + std::to_string(frame) + ", not " + std::to_string(next_));
    return;
  }
  ++next_;
  {
    std::lock_guard<std::mutex> l(mutex_);
    frames_.push_back({frame, buttons, std::move(pokes), check, picture_crc});
  }
  wake_.notify_one();
}

void ClipShadow::stop() {
  if (thread_.joinable()) {
    {
      std::lock_guard<std::mutex> l(mutex_);
      stop_ = true;
    }
    wake_.notify_one();
    thread_.join();
  }
  std::deque<Kept> gone;  // freed after the lock, as in work()
  std::lock_guard<std::mutex> l(mutex_);
  frames_.clear();
  gone.swap(kept_);
}

std::shared_ptr<const std::vector<uint8_t>> ClipShadow::before(uint64_t frame) const {
  std::lock_guard<std::mutex> l(mutex_);
  for (auto it = kept_.rbegin(); it != kept_.rend(); ++it)
    if (it->frame < frame) return it->state;
  return nullptr;
}

void ClipShadow::lose(const std::string &why) {
  if (lost_.exchange(true)) return;
  runlog::line("clip: the board in the background stopped (" + why + "); clips catch up from the states it kept before");
}

void ClipShadow::work(Start s) {
  if (s.lower) lower_this_thread();
  try {
    // The board, as the credit's began (or from its state), as the clip engine makes its own (clip.cpp).
    ibara::Roms roms = *s.roms;
    s.roms.reset();
    ibara::Machine m(std::move(roms), s.clock);
    m.set_sound_recording(true);
    m.set_cpu_timing(s.timing);
    m.set_eeprom(s.eeprom);
    if (s.recompiler) ibara::recomp::use_recompiler(m);
    if (s.state) {
      m.load_state(*s.state);
      m.set_cpu_timing(s.timing);
    }
    if (m.frame() != s.frame) return lose("its start is at frame " + std::to_string(m.frame()));
    std::vector<int16_t> sound;
    for (;;) {
      Frame f;
      {
        std::unique_lock<std::mutex> l(mutex_);
        wake_.wait(l, [this] { return stop_ || !frames_.empty(); });
        if (stop_) return;
        f = std::move(frames_.front());
        frames_.pop_front();
      }
      if (f.frame != m.frame() + 1) return lose("it was handed frame " + std::to_string(f.frame));
      for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b)
        m.set_button(static_cast<ibara::Button>(b), (f.buttons >> b) & 1u);
      for (const ReplayPoke &p : f.pokes) apply_poke(m, p);
      m.run_frame();
      sound.clear();
      m.take_sound(sound);  // made as the player's board makes it, and let go
      at_ = m.frame();
      if (f.check && m.picture_crc() != f.picture) return lose("its picture differs at frame " + std::to_string(f.frame));
      if (s.every && m.frame() % s.every == 0) {
        const auto t0 = std::chrono::steady_clock::now();
        auto state = std::make_shared<const std::vector<uint8_t>>(m.save_state());
        const auto us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        if (us > save_us_.load()) save_us_ = us;
        // The oldest let go after the lock is: freeing a state of 40 MB takes time, and the loop hands its frames over
        // under the same lock.
        std::vector<std::shared_ptr<const std::vector<uint8_t>>> gone;
        {
          std::lock_guard<std::mutex> l(mutex_);
          kept_.push_back({m.frame(), std::move(state)});
          while (kept_.size() > s.keep) {
            gone.push_back(std::move(kept_.front().state));
            kept_.pop_front();
          }
        }
        gone.clear();
        ++made_;
      }
    }
  } catch (const std::exception &e) {
    lose(std::string("it failed: ") + e.what());
  }
}

}  // namespace rg
