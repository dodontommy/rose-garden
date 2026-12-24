// Clips (clip.h): the credit played again on a board of its own and written out with an encoder (clip_codec.h).
#include "clip.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <mutex>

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

#include <cerrno>
#endif

#include "data_dir.h"
#include "file_replace.h"
#include "limiter.h"
#include "machine_engine.h"
#include "run_log.h"
#include "strings.h"
#include "utf8.h"

namespace rg {

namespace {

std::mutex g_pretend_mutex;
std::optional<uint64_t> g_pretend_free;
std::mutex g_name_mutex;  // two jobs choosing a file's name at once

// The worker gives way to everything else: the game the player plays comes first. Returns what the system says the
// thread's priority is now, and whether that is lower than a normal thread's.
std::string lower_priority(bool &lowered) {
#ifdef _WIN32
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
  const int p = GetThreadPriority(GetCurrentThread());
  lowered = p != THREAD_PRIORITY_ERROR_RETURN && p < THREAD_PRIORITY_NORMAL;
  return "Windows thread priority " + std::to_string(p) + " (normal 0)";
#elif defined(__APPLE__)
  pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
  const qos_class_t q = qos_class_self();
  lowered = q == QOS_CLASS_UTILITY;
  return std::string("QoS class ") + (q == QOS_CLASS_UTILITY ? "utility" : std::to_string(q)) +
         " (below the default)";
#else
  // Linux: a thread's own nice value (setpriority with a thread's id sets that thread alone).
  const auto tid = static_cast<id_t>(syscall(SYS_gettid));
  setpriority(PRIO_PROCESS, tid, 15);
  errno = 0;
  const int n = getpriority(PRIO_PROCESS, tid);
  lowered = errno == 0 && n > 0;
  return "nice " + std::to_string(n) + " (normal 0)";
#endif
}

double since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

std::string megabytes(uint64_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20); }

// The board's sound on its way to the clip: the amplifier the program plays it with (GameDesc::sound_gain, at full
// volume), three times the samples (16 to 48 kHz, a windowed-sinc filter in three phases) and the program's own limiter
// (limiter.h), as the player hears it. The filter's and the limiter's delays are taken out, so sample 0 out is sample 0
// in.
class SoundChain {
 public:
  explicit SoundChain(float gain) : gain_(gain) {
    // 145 taps: a delay of 72 samples out (24 in); passes to 7.2 kHz, stops from 8.8 kHz (Kaiser window, beta 8).
    constexpr int kTaps = 145;
    constexpr double kCut = 8000.0 / clip::kAudioRate, kBeta = 8.0, kPi = 3.14159265358979323846;
    auto i0 = [](double x) {
      double sum = 1, term = 1;
      for (int k = 1; k < 30; ++k) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
      }
      return sum;
    };
    taps_.resize(kTaps);
    const double mid = (kTaps - 1) / 2.0;
    for (int n = 0; n < kTaps; ++n) {
      const double t = n - mid;
      const double sinc = t == 0 ? 1.0 : std::sin(kPi * 2 * kCut * t) / (kPi * 2 * kCut * t);
      const double r = t / mid;
      const double w = i0(kBeta * std::sqrt(std::max(0.0, 1 - r * r))) / i0(kBeta);
      taps_[static_cast<size_t>(n)] = static_cast<float>(3 * 2 * kCut * sinc * w);
    }
    history_.assign(kTaps / 3 + 1, 0.0f);
    skip_ = static_cast<size_t>(mid) + Limiter::latency(clip::kAudioRate);
  }

  // Takes the board's samples; what is ready comes out in `ready`.
  void push(const std::vector<int16_t> &in) {
    scratch_.clear();
    const size_t per = history_.size();
    for (const int16_t s : in) {
      std::rotate(history_.rbegin(), history_.rbegin() + 1, history_.rend());
      history_[0] = s / 32768.0f * gain_;
      for (size_t p = 0; p < 3; ++p) {
        float y = 0;
        for (size_t k = 0; k < per && p + 3 * k < taps_.size(); ++k) y += taps_[p + 3 * k] * history_[k];
        scratch_.push_back(y);
      }
    }
    limiter_.process(scratch_.data(), scratch_.size(), 1, clip::kAudioRate);
    for (const float f : scratch_) {
      if (skip_) {
        --skip_;
        continue;
      }
      ready.push_back(static_cast<int16_t>(std::clamp(std::lround(f * 32767.0f), -32768L, 32767L)));
    }
  }

  std::vector<int16_t> ready;

 private:
  float gain_;
  std::vector<float> taps_, history_, scratch_;
  Limiter limiter_;
  size_t skip_ = 0;
};

std::string stamp_now() {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char b[32];
  std::strftime(b, sizeof b, "%Y%m%d-%H%M%S", &tm);
  return b;
}

}  // namespace

void clip_last_seconds(uint64_t frames, double seconds, uint64_t &first, uint64_t &last) {
  const auto span = static_cast<uint64_t>(std::llround(seconds * clip::kRateNum / clip::kRateDen));
  last = frames;
  first = frames > span ? frames - span + 1 : 1;
}

std::filesystem::path clips_dir(const std::filesystem::path &data_dir, const std::string &game_id) {
  return game_dir(data_dir, game_id) / "clips";
}

void upright_picture(const std::vector<uint32_t> &screen, std::vector<uint32_t> &out) {
  // As App::update_picture: MAME shows the board's picture turned 270 degrees, its right edge at the top.
  constexpr int SW = ibara::Machine::kScreenWidth, W = ibara::Machine::kScreenHeight, H = SW;
  out.resize(static_cast<size_t>(W) * H);
  if (screen.size() < static_cast<size_t>(W) * H) return;
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) out[static_cast<size_t>(y) * W + x] = screen[static_cast<size_t>(x) * SW + (SW - 1 - y)];
}

void ClipJob::pretend_free_space(std::optional<uint64_t> bytes) {
  std::lock_guard<std::mutex> l(g_pretend_mutex);
  g_pretend_free = bytes;
}

bool ClipJob::start(ClipRequest request) {
  if (running()) return false;
  if (thread_.joinable()) thread_.join();
  cancel_ = false;
  writing_ = false;
  done_ = 0;
  total_ = 1;
  file_.clear();
  error_.clear();
  detail_.clear();
  encoder_.clear();
  disk_full_ = false;
  seconds_ = catch_up_seconds_ = 0;
  frames_run_ = needed_ = 0;
  video_bitrate_ = attempts_ = 0;
  priority_.clear();
  lowered_ = false;
  state_.store(State::kRunning, std::memory_order_release);
  thread_ = std::thread(&ClipJob::run, this, std::move(request));
  return true;
}

void ClipJob::cancel() {
  cancel_ = true;
  if (thread_.joinable()) thread_.join();
}

float ClipJob::progress() const {
  if (state() == State::kDone) return 1.0f;
  return std::min(1.0f, static_cast<float>(done_.load()) / static_cast<float>(std::max<uint64_t>(1, total_.load())));
}

void ClipJob::fail(std::string player, std::string log, bool disk_full) {
  error_ = std::move(player);
  detail_ = std::move(log);
  disk_full_ = disk_full;
}

void ClipJob::run(ClipRequest r) {
  bool lowered = false;
  priority_ = r.background ? lower_priority(lowered) : std::string("normal (the self-test's)");
  lowered_ = lowered;
  const auto started = std::chrono::steady_clock::now();
  std::filesystem::path work, part;
  std::error_code ec;
  State end = State::kFailed;
  std::unique_ptr<clip::Encoder> enc;
  std::unique_ptr<ibara::Machine> m;
  auto finish = [&](State s) {
    end = s;
    // The encoder closes its files before they go (Windows removes no file that is open).
    enc.reset();
    m.reset();
    if (s != State::kDone) {
      if (!work.empty()) std::filesystem::remove(work, ec);
      if (!part.empty()) std::filesystem::remove(part, ec);
    }
    seconds_ = since(started);
  };
  auto make = [&] {
    if (!r.game || r.first < 1 || r.last < r.first || r.last > r.replay.frames) {
      fail(tr(S::kClipBadRange), "frames " + std::to_string(r.first) + " to " + std::to_string(r.last) +
                                     " of a recording of " + std::to_string(r.replay.frames));
      return finish(State::kFailed);
    }
    const std::string id = r.game->id;
    const std::filesystem::path dir = clips_dir(r.data_dir, id);
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      fail(format(tr(S::kClipFailed), {format(tr(S::kIoCannotMakeFolder), {path_to_utf8(dir), ec.message()})}),
           "cannot make " + path_to_utf8(dir) + ": " + ec.message());
      return finish(State::kFailed);
    }

    // The encoder: the system's own where it has one, else the free one.
    std::string why;
    bool use_free = r.encoder != clip::EncoderKind::kSystem;
    if (!use_free) enc = clip::make_system_encoder(why);
    if (!enc) {
      std::string why_free;
      enc = clip::make_free_encoder(why_free);
      use_free = true;
      if (!enc) {
        const std::string all = why.empty() ? why_free : why_free.empty() ? why : why + "; " + why_free;
        fail(why == "media-foundation" ? tr(S::kClipNoMediaFoundation) : tr(S::kClipNoEncoder),
             "no encoder: " + all);
        return finish(State::kFailed);
      }
    }
    encoder_ = enc->describe();

    // The picture's rate: the most, or what fits in the size asked for.
    const uint64_t frames = r.last - r.first + 1;
    const double secs = static_cast<double>(frames) * clip::kRateDen / clip::kRateNum;
    const std::string limit_mb = std::to_string((r.max_bytes + 500'000) / 1'000'000);
    video_bitrate_ = clip::video_bitrate_for(r.max_bytes, secs);
    if (video_bitrate_ == 0) {
      fail(format(tr(S::kClipTooBig), {limit_mb}), "a clip of " + std::to_string(secs) + " s does not fit in " +
                                                       std::to_string(r.max_bytes) + " bytes at the least rate");
      return finish(State::kFailed);
    }
    enc->set_video_bitrate(video_bitrate_);

    // Room for it: the encoder's work file and the finished file side by side, with some to spare.
    needed_ = static_cast<uint64_t>(secs * (video_bitrate_ + clip::kAudioBitrate) / 8 * 2.5) + (8u << 20);
    auto free_space = [&] {
      std::lock_guard<std::mutex> l(g_pretend_mutex);
      if (g_pretend_free) return *g_pretend_free;
      std::error_code e;
      const auto sp = std::filesystem::space(dir, e);
      return e ? UINT64_MAX : static_cast<uint64_t>(sp.available);
    };
    auto full = [&](const std::string &log) {
      fail(format(tr(S::kClipDiskFull), {megabytes(needed_), megabytes(std::min<uint64_t>(free_space(), needed_))}),
           log, true);
      return finish(State::kFailed);
    };
    if (const uint64_t avail = free_space(); avail < needed_)
      return full("the disk is full: " + std::to_string(needed_) + " bytes needed, " + std::to_string(avail) + " free");

    // A name no clip has, nor one being made (its temporary files are there).
    const std::string stamp = stamp_now(), ext = enc->extension();
    std::unique_lock<std::mutex> naming(g_name_mutex);
    std::string name = id + "-" + stamp;
    for (int n = 2; std::filesystem::exists(dir / (name + ext), ec) ||
                    std::filesystem::exists(dir / ("." + name + ext + ".work"), ec) ||
                    std::filesystem::exists(dir / ("." + name + ext + ".part"), ec);
         ++n)
      name = id + "-" + stamp + "-" + std::to_string(n);
    const std::filesystem::path out = dir / (name + ext);
    work = dir / ("." + name + ext + ".work");
    part = dir / ("." + name + ext + ".part");
    // Taken at once, so a job started in the same second takes another name.
    if (clip::OutFile claim; !claim.open(work) || !claim.close()) {
      if (claim.disk_full()) return full(claim.error());
      fail(format(tr(S::kClipFailed), {claim.error()}), claim.error());
      return finish(State::kFailed);
    }
    naming.unlock();

    // Made once; once more, at a lower rate, when a size was asked for and the file came out over it.
    ibara::Roms roms = std::move(r.roms);
    for (attempts_ = 1;; ++attempts_) {
      if (attempts_ > 1) {
        std::string w;
        enc = use_free ? clip::make_free_encoder(w) : clip::make_system_encoder(w);
        if (!enc) {
          fail(format(tr(S::kClipFailed), {w}), "no encoder the second time: " + w);
          return finish(State::kFailed);
        }
        enc->set_video_bitrate(video_bitrate_);
        done_ = 0;
      }
      // The board, as the credit's began (or from its state).
      m = std::make_unique<ibara::Machine>(std::move(roms), r.replay.clock);
      m->set_sound_recording(true);
      m->set_cpu_timing(r.replay.cpu_timing);
      m->set_eeprom(r.replay.eeprom);
      if (r.recompiler) ibara::recomp::use_recompiler(*m);
      if (!r.state.empty()) {
        try {
          m->load_state(r.state);
          m->set_cpu_timing(r.replay.cpu_timing);
        } catch (const std::exception &e) {
          fail(format(tr(S::kClipBadState), {e.what()}), std::string("the state would not load: ") + e.what());
          return finish(State::kFailed);
        }
        if (m->frame() >= r.first) {
          fail(format(tr(S::kClipBadState), {"frame " + std::to_string(m->frame())}),
               "the state is at frame " + std::to_string(m->frame()) + ", not before " + std::to_string(r.first));
          return finish(State::kFailed);
        }
      }
      ReplayPlayer player(r.replay);
      const uint64_t start_frame = m->frame();
      constexpr uint64_t kTail = 4;  // frames past the last for the sound's filters
      total_ = r.last + kTail - start_frame;
      std::vector<int16_t> sound;
      auto step = [&] {
        player.apply(*m);
        m->run_frame();
        sound.clear();
        m->take_sound(sound);
        ++frames_run_;
        done_.fetch_add(1);
      };
      while (m->frame() < r.first) {
        if (cancel_) return finish(State::kCancelled);
        step();
      }
      catch_up_seconds_ = since(started);
      writing_ = true;

      // The clip: frame i is the picture after board frame first + i; the sound runs on from the end of frame first.
      if (clip::Failure f = enc->open(work)) {
        if (f.disk_full) return full(f.text);
        fail(format(tr(S::kClipFailed), {f.text}), f.text);
        return finish(State::kFailed);
      }
      const int64_t audio_total = clip::audio_samples_for(static_cast<int64_t>(frames));
      int64_t audio_given = 0;
      SoundChain chain(r.game->sound_gain);
      std::vector<uint32_t> upright;
      clip::Frame420 yuv;
      auto give_audio = [&]() -> clip::Failure {
        const int64_t n = std::min<int64_t>(static_cast<int64_t>(chain.ready.size()), audio_total - audio_given);
        if (n <= 0) {
          chain.ready.clear();
          return {};
        }
        clip::Failure f = enc->audio(chain.ready.data(), static_cast<size_t>(n));
        audio_given += n;
        chain.ready.clear();
        return f;
      };
      for (uint64_t i = 0; i < frames; ++i) {
        if (cancel_) return finish(State::kCancelled);
        if (i > 0) {
          step();
          chain.push(sound);
          if (clip::Failure f = give_audio()) {
            if (f.disk_full) return full(f.text);
            fail(format(tr(S::kClipFailed), {f.text}), f.text);
            return finish(State::kFailed);
          }
        }
        upright_picture(m->screen(), upright);
        clip::to_frame420(upright, yuv);
        if (clip::Failure f = enc->video(yuv)) {
          if (f.disk_full) return full(f.text);
          fail(format(tr(S::kClipFailed), {f.text}), f.text);
          return finish(State::kFailed);
        }
      }
      // The sound of the last frame's time, and what the filters still hold.
      for (uint64_t extra = 0; audio_given < audio_total && extra < 3 * kTail; ++extra) {
        if (cancel_) return finish(State::kCancelled);
        step();
        chain.push(sound);
        if (clip::Failure f = give_audio()) {
          if (f.disk_full) return full(f.text);
          fail(format(tr(S::kClipFailed), {f.text}), f.text);
          return finish(State::kFailed);
        }
      }
      if (audio_given < audio_total) {
        fail(format(tr(S::kClipFailed), {"sound"}), "the sound came short: " + std::to_string(audio_given) + " of " +
                                                        std::to_string(audio_total) + " samples");
        return finish(State::kFailed);
      }
      if (cancel_) return finish(State::kCancelled);
      if (clip::Failure f = enc->finish(part)) {
        if (f.disk_full) return full(f.text);
        fail(format(tr(S::kClipFailed), {f.text}), f.text);
        return finish(State::kFailed);
      }
      enc.reset();
      const uint64_t bytes = std::filesystem::file_size(part, ec);
      if (r.max_bytes == 0 || ec || bytes <= r.max_bytes) {
        m.reset();
        break;
      }
      // Over the size asked for: the rate cut by as much as it came out over, and a tenth more.
      const double share = static_cast<double>(r.max_bytes) / static_cast<double>(bytes);
      const int lower = static_cast<int>(video_bitrate_ * share * 0.9);
      runlog::line("clip: " + std::to_string(bytes) + " bytes at " + std::to_string(video_bitrate_) + " bit/s, over " +
                   std::to_string(r.max_bytes) + (attempts_ < 2 ? "; made again at " + std::to_string(lower) : ""));
      if (attempts_ >= 2 || lower < clip::kMinVideoBitrate) {
        fail(format(tr(S::kClipTooBig), {limit_mb}), "the clip came out at " + std::to_string(bytes) + " bytes at " +
                                                         std::to_string(video_bitrate_) + " bit/s, over " +
                                                         std::to_string(r.max_bytes));
        return finish(State::kFailed);
      }
      video_bitrate_ = lower;
      roms = m->roms();
      m.reset();
      std::filesystem::remove(part, ec);
    }  // the next making
    std::filesystem::remove(work, ec);
    replace_file(part, out, ec);
    if (ec) {
      fail(format(tr(S::kClipFailed), {format(tr(S::kIoCannotReplace), {path_to_utf8(out.filename()), ec.message()})}),
           "cannot rename " + path_to_utf8(part) + " to " + path_to_utf8(out) + ": " + ec.message());
      return finish(State::kFailed);
    }
    file_ = out;
    done_ = total_.load();
    finish(State::kDone);
  };
  try {
    make();
  } catch (const std::exception &e) {
    fail(format(tr(S::kClipFailed), {e.what()}), std::string("stopped by an exception: ") + e.what());
    finish(State::kFailed);
  }
  if (end == State::kFailed) runlog::line("clip: failed: " + detail_);
  state_.store(end, std::memory_order_release);
}

}  // namespace rg
