// The clips' self-test (clip.h), the group `clip`: no start of the program, the engine alone, as the program will use
// it. For each game whose set is at hand (Ibara's is the self-test's; the others' zips are looked for in
// ROSEGARDEN_SELFTEST_ROMS):
//
//   1. The test's own board plays a credit with scenarios/long-play.toml's presses (the coin at 1500) to a second past
//      the clip, recording it as the program records a credit (Replay::note), and keeps the pictures and the sound the
//      clip must show.
//   2. A ten-second clip (600 frames) of that credit is made by the engine: Ibara's from a state the credit saved five
//      seconds before the clip (a long credit's way), Black Label's as the present credit so far, its last ten seconds
//      (clip_last_seconds), Pink Sweets' from power-on. Where both encoders are built (a Mac for one processor) Ibara is
//      made by each.
//   3. The file is read back by the system's own player framework (MP4: AVFoundation, Media Foundation) or the
//      test's own reader and the codecs' decoders (WebM): the frames, the size, the length of the picture and of the
//      sound, the picture against the board's at given frames (and nearer to that frame's than to its neighbours'),
//      and the sound against the board's at the start and at the end (in step to a frame).
//
// `clip-pace` measures play while a clip is made: a board on this thread runs one frame, then four, each 1/60.024 s
// (four: the work a computer four times slower does for one), alone, beside a clip of Ibara's made at the program's low
// priority, and alone again, in short turns; what it keeps of its pace is judged by the middle of several turns. And as
// fast as it goes on one processor, where a clip that does not give way (a normal priority) takes half of it.
// `clip-small`: Ibara's clip again, asked to fit in a third of what Discord takes (ClipRequest::max_bytes), checked as
// the others and against its size; and a clip too long for its size, refused at once.
// `clip-disk-full` and `clip-cancel`: a disk with too little room, and a clip stopped half-way; nothing is left behind.
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "clip.h"
#include "clip_codec.h"
#include "cpu_time.h"
#include "machine_engine.h"
#include "png.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "strings.h"
#include "utf8.h"
#include "selftest_groups.h"

// After the program's own headers: windows.h's macros (near, far) would change them.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace rg {
namespace {

constexpr uint64_t kCoinAt = 1500;
constexpr uint64_t kClipFrames = 600;              // ten seconds at 60.024 frames a second (9.996 s)
constexpr uint64_t kFirst = kCoinAt + 700;         // in play, the ship firing
constexpr uint64_t kLast = kFirst + kClipFrames - 1;
constexpr uint64_t kRecorded = kLast + 60;         // the credit goes on a second past the clip
constexpr uint64_t kStateAt = kFirst - 300;        // Ibara's clip starts from a state taken here
constexpr uint64_t kSmallBytes = clip::kShareBytes / 3;  // clip-small's: ten seconds of thirty to post on Discord
const int64_t kChecked[] = {0, 1, 150, 300, 451, 598, 599};  // the clip's frames compared with the board's
constexpr int kNear = 2;                           // and the board's frames this far either side

using Clock = std::chrono::steady_clock;

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

std::string fixed(double v, int decimals) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", decimals, v);
  return b;
}

// One game's part.
struct GameClip {
  const GameDesc *game = nullptr;
  std::filesystem::path set;
  std::string problem;           // what stopped it before a clip could be checked
  ibara::Roms roms;
  Replay replay;                 // the credit, as recorded to kRecorded
  Replay so_far;                 // the recording as it stood after kLast (Black Label's clip)
  std::vector<uint8_t> state;    // taken after frame kStateAt
  std::map<uint64_t, std::vector<uint32_t>> board;  // upright pictures by board frame
  std::vector<int16_t> sound;    // the board's samples from the end of kFirst on
  // The clips made of it: by kind (system, free).
  struct Made {
    clip::EncoderKind kind;
    uint64_t max_bytes = 0;       // the size it was asked to fit in (clip-small's), 0 none
    std::unique_ptr<ClipJob> job;
    std::vector<float> progress;  // as seen while it ran
    clip::Readback back;
    std::string verdict;          // empty when every check passed
    std::string note;
  };
  std::vector<Made> made;
};

bool read_set(GameClip &g) {
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    g.problem = "its set could not be read: " + describe(r.problems);
    return false;
  }
  const ibara::Game *mg = ibara::find_game(g.game->mame_set);
  if (!mg) {
    g.problem = "the machine does not know it";
    return false;
  }
  try {
    g.roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                     std::move(r.files.data[2]), r.files.data[3], *mg);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return false;
  }
  return true;
}

// Step 1: the credit on the test's own board.
void play_credit(GameClip &g) {
  const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};
  ibara::Machine m(g.roms, clock);
  m.set_sound_recording(true);
  m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(m);
  g.replay.begin(g.game->id, clock, m.eeprom());
  g.replay.cpu_timing = m.cpu_timing();
  std::vector<int16_t> s;
  std::vector<uint32_t> up;
  while (m.frame() < kRecorded) {
    const uint64_t f = m.frame() + 1;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      m.set_button(button, f >= kCoinAt && long_play_held(button, f - kCoinAt));
    }
    g.replay.note(m);
    m.run_frame();
    s.clear();
    m.take_sound(s);
    if (m.frame() > kFirst && m.frame() <= kLast + 3) g.sound.insert(g.sound.end(), s.begin(), s.end());
    if (m.frame() == kStateAt) g.state = m.save_state();
    if (m.frame() == kLast) g.so_far = g.replay;
    if (m.frame() >= kFirst - kNear && m.frame() <= kLast + kNear)
      for (const int64_t i : kChecked)
        if (std::llabs(static_cast<int64_t>(m.frame() - kFirst) - i) <= kNear) {
          upright_picture(m.screen(), up);
          g.board[m.frame()] = up;
          break;
        }
  }
}

// Mean absolute difference a channel between a decoded 720 x 960 picture (each board pixel's block read at its
// middle) and a board picture.
double difference(const std::vector<uint32_t> &decoded, const std::vector<uint32_t> &board) {
  if (decoded.size() != static_cast<size_t>(clip::kWidth) * clip::kHeight || board.size() != 240u * 320u) return 1e9;
  double sum = 0;
  for (int y = 0; y < 320; ++y)
    for (int x = 0; x < 240; ++x) {
      const uint32_t a = decoded[static_cast<size_t>(y * clip::kScale + 1) * clip::kWidth + x * clip::kScale + 1];
      const uint32_t b = board[static_cast<size_t>(y) * 240 + x];
      for (int c = 0; c < 24; c += 8)
        sum += std::abs(static_cast<int>((a >> c) & 0xff) - static_cast<int>((b >> c) & 0xff));
    }
  return sum / (240.0 * 320.0 * 3.0);
}

double board_difference(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) {
  double sum = 0;
  for (size_t i = 0; i < a.size() && i < b.size(); ++i)
    for (int c = 0; c < 24; c += 8)
      sum += std::abs(static_cast<int>((a[i] >> c) & 0xff) - static_cast<int>((b[i] >> c) & 0xff));
  return sum / (static_cast<double>(a.size()) * 3.0);
}

// The lag (in 48 kHz samples) at which the clip's sound best matches the board's over `len` samples from the clip's
// sample `at`, searched over +-`reach`, and how well (a correlation, 1 the same shape). The board's 16 kHz samples are
// spread to 48 kHz by straight lines between them (the test's own, not the program's filter).
std::pair<int, double> sound_lag(const std::vector<float> &clip, const std::vector<int16_t> &board, int64_t at,
                                 int64_t len, int reach) {
  auto board48 = [&](int64_t i) -> double {
    if (i < 0) return 0;
    const int64_t k = i / 3, r = i % 3;
    const double a = k < static_cast<int64_t>(board.size()) ? board[static_cast<size_t>(k)] : 0;
    const double b = k + 1 < static_cast<int64_t>(board.size()) ? board[static_cast<size_t>(k + 1)] : a;
    return a + (b - a) * r / 3.0;
  };
  int best = 0;
  double best_c = -2;
  for (int lag = -reach; lag <= reach; ++lag) {
    double xy = 0, xx = 0, yy = 0;
    for (int64_t i = at; i < at + len; i += 2) {
      const int64_t ci = i + lag;
      if (ci < 0 || ci >= static_cast<int64_t>(clip.size())) continue;
      const double x = clip[static_cast<size_t>(ci)], y = board48(i);
      xy += x * y;
      xx += x * x;
      yy += y * y;
    }
    const double c = xx > 0 && yy > 0 ? xy / std::sqrt(xx * yy) : 0;
    if (c > best_c) {
      best_c = c;
      best = lag;
    }
  }
  return {best, best_c};
}

// Step 3 for one clip.
void check_clip(GameClip &g, GameClip::Made &k) {
  std::string wrong;
  auto bad = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
  const ClipJob &job = *k.job;
  if (job.state() != ClipJob::State::kDone) {
    k.verdict = "the clip was not made: " + job.detail();
    return;
  }
  const std::filesystem::path dir = clips_dir(job.file().parent_path().parent_path().parent_path(), g.game->id);
  if (job.file().parent_path() != dir) bad("it was written to " + path_to_utf8(job.file()) + ", not in clips/");
  std::error_code ec;
  for (const auto &f : std::filesystem::directory_iterator(job.file().parent_path(), ec))
    if (f.path().filename().string().front() == '.') bad("a temporary file was left: " + path_to_utf8(f.path().filename()));
  // Its progress went up, and to the end (a clip made a second time to fit its size starts again).
  for (size_t i = 1; i < k.progress.size() && job.attempts() == 1; ++i)
    if (k.progress[i] + 1e-6f < k.progress[i - 1]) {
      bad("its progress went back");
      break;
    }
  if (job.progress() < 1.0f) bad("its progress ended at " + fixed(job.progress(), 3));

  std::set<int64_t> want;
  for (const int64_t i : kChecked) want.insert(i);
  k.back = clip::read_clip(job.file(), want);
  const clip::Readback &b = k.back;
  if (!b.problem.empty()) {
    k.verdict = "read back by " + b.reader + ": " + b.problem;
    return;
  }
  const double frame = static_cast<double>(clip::kRateDen) / clip::kRateNum;
  const double length = kClipFrames * frame;
  // Frames, size, length.
  if (b.frames != static_cast<int64_t>(kClipFrames))
    bad(std::to_string(b.frames) + " frames, not " + std::to_string(kClipFrames));
  if (b.width != clip::kWidth || b.height != clip::kHeight)
    bad(std::to_string(b.width) + " x " + std::to_string(b.height) + ", not 720 x 960");
  if (std::abs(b.duration - length) > frame) bad("its length is " + fixed(b.duration, 4) + " s, not " + fixed(length, 4));
  if (std::abs(b.first_pts) > 0.001) bad("its first picture is at " + fixed(b.first_pts, 4) + " s");
  if (std::abs(b.mean_frame - frame) > 0.00001)
    bad("a frame lasts " + fixed(b.mean_frame * 1000, 4) + " ms, not " + fixed(frame * 1000, 4));
  if (b.nominal_fps < 59.9 || b.nominal_fps > 60.1) bad("the reader says " + fixed(b.nominal_fps, 3) + " frames a second");

  // The pictures: each close to the board's own frame, and closer to it than to its neighbours (where they differ).
  double worst = 0;
  std::string seen;
  for (const auto &[i, px] : b.pictures) {
    const uint64_t f = kFirst + static_cast<uint64_t>(i);
    const double d = difference(px, g.board[f]);
    worst = std::max(worst, d);
    seen += (seen.empty() ? "" : ", ") + std::to_string(i) + ": " + fixed(d, 2);
    // Within 10 of 255 a channel on the mean: what H.264 and VP8 at 10 Mbit/s keep of the busiest stretch measured
    // (Ibara's sea, 7.1 and 8.4); a clip made to fit a size, at about 2 Mbit/s, within 20 (Media Foundation's H.264
    // at 2.09 kept up to 15.5 of that sea, soft but every ship there). Which frame it is, the test below tells: nearer
    // its own than its neighbours.
    const double most = k.max_bytes ? 20.0 : 10.0;
    if (d > most) bad("frame " + std::to_string(i) + " is " + fixed(d, 2) + " a channel from the board's");
    for (int o = -kNear; o <= kNear; ++o) {
      if (!o || !g.board.count(f + o)) continue;
      const double apart = board_difference(g.board[f], g.board[f + o]);
      if (apart < 2 * d + 1.0) continue;  // the board hardly moved: no telling them apart
      const double other = difference(px, g.board[f + o]);
      if (other <= d)
        bad("frame " + std::to_string(i) + " is nearer the board's frame " + std::to_string(f + o) + " (" +
            fixed(other, 2) + ") than its own (" + fixed(d, 2) + ")");
    }
  }
  if (b.pictures.size() != std::size(kChecked)) bad("only " + std::to_string(b.pictures.size()) + " pictures decoded");

  // The sound: its rate, its length, and in step with the board's at the start and at the end.
  const int64_t samples = clip::audio_samples_for(kClipFrames);
  const int64_t frame_samples = clip::kAudioRate * clip::kRateDen / clip::kRateNum;  // 799
  std::vector<float> a = b.audio;
  std::string skip_note;
  if (b.audio_rate != clip::kAudioRate) bad("the sound is at " + std::to_string(b.audio_rate) + " Hz");
  if (b.declared_skip > 0 && std::llabs(static_cast<int64_t>(a.size()) - samples - b.declared_skip) <= frame_samples &&
      std::llabs(static_cast<int64_t>(a.size()) - samples) > frame_samples) {
    // The reader left the encoder's priming in (it did not apply the edit list): taken off as a player that does.
    a.erase(a.begin(), a.begin() + std::min<int64_t>(b.declared_skip, static_cast<int64_t>(a.size())));
    skip_note = ", the reader left the " + std::to_string(b.declared_skip) + " samples of priming the edit list skips";
  }
  if (std::llabs(static_cast<int64_t>(a.size()) - samples) > frame_samples)
    bad("the sound lasts " + std::to_string(a.size()) + " samples, not " + std::to_string(samples));
  const int64_t window = 3 * clip::kAudioRate;
  const auto [lag0, c0] = sound_lag(a, g.sound, clip::kAudioRate / 2, window, 2400);
  const auto [lag1, c1] = sound_lag(a, g.sound, samples - window - clip::kAudioRate / 4, window, 2400);
  if (std::abs(lag0) > frame_samples || c0 < 0.8)
    bad("the sound's start is " + fixed(lag0 * 1000.0 / clip::kAudioRate, 2) + " ms from the board's (correlation " +
        fixed(c0, 3) + ")");
  if (std::abs(lag1) > frame_samples || c1 < 0.8)
    bad("the sound's end is " + fixed(lag1 * 1000.0 / clip::kAudioRate, 2) + " ms from the board's (correlation " +
        fixed(c1, 3) + ")");

  std::error_code e2;
  const auto bytes = std::filesystem::file_size(job.file(), e2);
  std::string fit;
  if (k.max_bytes) {
    // It fits the size asked for, at a rate below the most, and was made so (the rate the engine chose for it).
    const int want_rate =
        clip::video_bitrate_for(k.max_bytes, static_cast<double>(kClipFrames) * clip::kRateDen / clip::kRateNum);
    if (e2 || bytes > k.max_bytes)
      bad(std::to_string(bytes) + " bytes, over the " + std::to_string(k.max_bytes) + " asked for");
    if (job.attempts() == 1 && job.video_bitrate() != want_rate)
      bad("made at " + std::to_string(job.video_bitrate()) + " bit/s, not the " + std::to_string(want_rate) + " chosen");
    if (job.video_bitrate() >= clip::kVideoBitrate || job.video_bitrate() < clip::kMinVideoBitrate)
      bad("made at " + std::to_string(job.video_bitrate()) + " bit/s");
    fit = " (" + std::to_string(bytes) + " bytes of the " + std::to_string(k.max_bytes) + " asked for, the picture at " +
          fixed(job.video_bitrate() / 1e6, 2) + " Mbit/s, made " + (job.attempts() == 1 ? "once" : "twice") + ")";
  } else if (job.video_bitrate() != clip::kVideoBitrate) {
    bad("made at " + std::to_string(job.video_bitrate()) + " bit/s with no size asked for");
  }
  k.note = path_to_utf8(job.file().filename()) + " by " + job.encoder() + ", " + fixed(bytes / 1048576.0, 2) +
           " MB" + fit + ", made in " + fixed(job.seconds(), 1) + " s (" + std::to_string(job.board_frames()) +
           " board frames, " + fixed(job.catch_up_seconds(), 1) + " s of them before the first); read back by " +
           b.reader + " as " + b.codecs + ": " + std::to_string(b.frames) + " frames of " + std::to_string(b.width) +
           " x " + std::to_string(b.height) + ", " + fixed(b.duration, 4) + " s, a frame every " +
           fixed(b.mean_frame * 1000, 4) + " ms, " + fixed(b.nominal_fps, 3) + " frames a second as the reader says; " +
           "the picture a mean " + seen + " a channel from the board's; the sound " + std::to_string(a.size()) +
           " samples at " + std::to_string(b.audio_rate) + " Hz from " + fixed(b.audio_start * 1000, 2) + " ms" +
           (b.declared_skip >= 0 ? ", " + std::to_string(b.declared_skip) + " skipped as the file says" : "") + skip_note +
           ", " +
           fixed(lag0 * 1000.0 / clip::kAudioRate, 2) + " ms from the board's at its start (correlation " +
           fixed(c0, 3) + ") and " + fixed(lag1 * 1000.0 / clip::kAudioRate, 2) + " ms at its end (" + fixed(c1, 3) +
           ")";
  k.verdict = wrong;
}

// clip-pace: a board run `per` frames to the tick on this thread (0: as fast as it goes), for `seconds`, or until
// `until` says stop.
struct Pace {
  double board_fps = 0;
  double seconds = 0;  // how long it ran
};
template <class Until>
Pace pace(ibara::Machine &m, int per, double seconds, Until &&until) {
  std::vector<uint32_t> up;
  const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * clip::kRateDen / clip::kRateNum));
  const auto t0 = Clock::now();
  auto deadline = t0 + period;
  uint64_t frames = 0;
  while (per == 0 && since(t0) < seconds && !until()) {
    m.run_frame();
    upright_picture(m.screen(), up);
    ++frames;
  }
  while (per > 0 && since(t0) < seconds && !until()) {
    for (int i = 0; i < per; ++i) {
      m.run_frame();
      upright_picture(m.screen(), up);
      ++frames;
    }
    const auto now = Clock::now();
    if (now > deadline) {
      deadline = now + period;  // as the program's loop: a late frame does not make the next ones hurry
    } else {
      std::this_thread::sleep_until(deadline);
      deadline += period;
    }
  }
  const double took = since(t0);
  return {frames / std::max(1e-9, took), took};
}

// The turns of clip-pace at `per` board frames a tick (0: as fast as it goes, on one processor): what the board kept of
// its pace beside a clip.
constexpr double kPaceTurn = 0.5;  // seconds
// As fast as it goes, shorter: the board plays through the game's scenes many times faster, and their work differs.
constexpr double kFlatTurn = 0.25;
constexpr int kPaceTurnsMost = 12;
// The most a turn waits for its clip to write: before that its board catches up from its state (0.7 s on the gate's
// PC), and the turn is to be beside the encoding too.
constexpr double kCatchUpMost = 20;
struct PacePairs {
  int per = 1;
  double least = 0;  // the share of its pace alone the board must keep
  struct Turn {
    double alone = 0, beside = 0;  // board frames a second
  };
  std::vector<Turn> turns;
  // Turns not counted: the clip not writing when the turn was to begin, or not through the whole turn; and what the
  // last of those clips said, where it failed.
  int dropped = 0;
  std::string why;
  double middle() const {
    std::vector<double> kept;
    for (const Turn &t : turns) kept.push_back(t.alone > 0 ? t.beside / t.alone : 0);
    std::sort(kept.begin(), kept.end());
    return kept.empty() ? 0 : kept[(kept.size() - 1) / 2];
  }
  bool kept() const { return turns.size() >= 3 && middle() >= least; }
  std::string text() const {
    std::string s = (per == 0 ? std::string("as fast as it goes")
                              : std::to_string(per) + (per == 1 ? " frame" : " frames") + " a tick") +
                    ": " + fixed(100 * middle(), 1) +
                    "% kept in the middle of " + std::to_string(turns.size()) + " turns (at least " +
                    fixed(100 * least, 0) + "%), board frames a second alone/beside:";
    for (const Turn &t : turns) s += " " + fixed(t.alone, 1) + "/" + fixed(t.beside, 1);
    if (dropped)
      s += "; " + std::to_string(dropped) + " turn(s) NOT counted, the clip not writing through them" +
           (why.empty() ? "" : " (" + why + ")");
    return s;
  }
};

// For as long as it lives, the process runs on one logical processor of those it had (the highest of a core picked at
// random for each turn, so that two self-tests at once seldom meet, and never for every turn: a process's id would
// not do, Windows' are multiples of four), as on a computer of one core: with the board as
// fast as it goes, a clip that gives way takes nothing from it, and one that does not (a normal priority, or above)
// takes about half however many cores this computer has; the computer's other work, below the self-test's priority
// (the gate runs it above normal), cannot come between them. Linux: this thread's, which the clip's threads started
// after it take on. Where the system binds no thread to a processor (macOS), nothing changes.
class OneProcessor {
 public:
  OneProcessor() {
#ifdef _WIN32
    DWORD_PTR system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &had_, &system) || !had_) return;
    DWORD len = 0;
    GetLogicalProcessorInformation(nullptr, &len);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
    len = static_cast<DWORD>(info.size() * sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if (!GetLogicalProcessorInformation(info.data(), &len)) return;
    info.resize(len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    std::vector<int> cores;  // each core's highest processor the process may use
    for (const auto &i : info)
      if (i.Relationship == RelationProcessorCore && (i.ProcessorMask & had_))
        cores.push_back(static_cast<int>(std::bit_width(static_cast<uint64_t>(i.ProcessorMask & had_))) - 1);
    if (cores.empty()) return;
    std::sort(cores.begin(), cores.end());
    cpu_ = cores[std::random_device{}() % cores.size()];
    on_ = SetProcessAffinityMask(GetCurrentProcess(), DWORD_PTR{1} << cpu_) != 0;
#elif defined(__linux__)
    CPU_ZERO(&had_);
    if (sched_getaffinity(0, sizeof had_, &had_) != 0) return;
    std::vector<int> cpus;
    for (int i = 0; i < CPU_SETSIZE; ++i)
      if (CPU_ISSET(i, &had_)) cpus.push_back(i);
    if (cpus.empty()) return;
    cpu_ = cpus[std::random_device{}() % cpus.size()];
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(cpu_, &one);
    on_ = sched_setaffinity(0, sizeof one, &one) == 0;
#endif
  }
  ~OneProcessor() {
    if (!on_) return;
#ifdef _WIN32
    SetProcessAffinityMask(GetCurrentProcess(), had_);
#elif defined(__linux__)
    sched_setaffinity(0, sizeof had_, &had_);
#endif
  }
  OneProcessor(const OneProcessor &) = delete;
  OneProcessor &operator=(const OneProcessor &) = delete;
  std::string where() const {
    return on_ ? "logical processor " + std::to_string(cpu_) : "every processor (the system binds no thread to one)";
  }

 private:
  bool on_ = false;
  int cpu_ = -1;
#ifdef _WIN32
  DWORD_PTR had_ = 0;
#elif defined(__linux__)
  cpu_set_t had_;
#endif
};

// How busy the computer was: its load over the last minute, where the system tells it.
std::string load_note() {
#ifdef _WIN32
  return "";
#else
  double l[1] = {0};
  return getloadavg(l, 1) == 1 ? ", a load of " + fixed(l[0], 1) + " over the last minute" : "";
#endif
}

// Waits for a job, noting its progress as it goes.
void wait_for(GameClip::Made &k) {
  while (k.job->running()) {
    k.progress.push_back(k.job->progress());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  k.progress.push_back(k.job->progress());
}

// A picture: the board's frame 300 of the clip at three times beside the clip's own, as decoded. Its file's name, or
// empty when there is none.
std::string sheet(SelftestLog &log, GameClip &g, const GameClip::Made &k, const std::string &name) {
  const auto at = std::find_if(k.back.pictures.begin(), k.back.pictures.end(),
                               [](const auto &p) { return p.first == 300; });
  if (at == k.back.pictures.end()) return "";
  const std::vector<uint32_t> &bd = g.board[kFirst + static_cast<uint64_t>(at->first)];
  const std::vector<uint32_t> &px = at->second;
  constexpr int W = clip::kWidth * 2 + 16, H = clip::kHeight;
  std::vector<uint32_t> out(static_cast<size_t>(W) * H, 0x101018);
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < clip::kWidth; ++x) {
      if (bd.size() == 240u * 320u) out[static_cast<size_t>(y) * W + x] = bd[static_cast<size_t>(y / 3) * 240 + x / 3];
      if (px.size() == static_cast<size_t>(clip::kWidth) * clip::kHeight)
        out[static_cast<size_t>(y) * W + clip::kWidth + 16 + x] = px[static_cast<size_t>(y) * clip::kWidth + x];
    }
  const std::string shot = name + ".png";
  return ibara::write_png(log.out / shot, out, W, H) ? shot : "";
}

bool no_files_left(const std::filesystem::path &dir, std::string &found) {
  std::error_code ec;
  for (const auto &f : std::filesystem::directory_iterator(dir, ec))
    found += (found.empty() ? "" : ", ") + path_to_utf8(f.path().filename());
  return found.empty();
}

}  // namespace

void clip_selftests(SelftestLog &log, const Options &options) {
  const char *names[] = {"clip-ibara", "clip-blk", "clip-pink"};
  if (!options.game) {
    for (const char *n : names) log.steps.push_back({n, false, "", "no ROM set given"});
    for (const char *n : {"clip-small", "clip-pace", "clip-disk-full", "clip-cancel"})
      log.steps.push_back({n, false, "", "no ROM set given"});
    return;
  }
  std::error_code ec;
  // The words the engine tells the player, in English (no start of the program has read them here).
  load_languages({program_dir() / "lang"});
  set_language("en");
  const std::filesystem::path data = options.data / "selftest-clip";
  std::filesystem::remove_all(data, ec);
  std::filesystem::create_directories(data, ec);
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");

  // The games at hand, each step's name beside it.
  std::vector<std::unique_ptr<GameClip>> all;
  std::vector<std::string> step_of;
  size_t n = 0;
  for (const GameDesc &g : games()) {
    if (!g.playable || n >= std::size(names)) continue;
    const char *step = names[n++];
    const bool given = &g == &default_game();
    const std::filesystem::path set = given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) {
      log.steps.push_back({step, true, "",
                           std::string("skipped: ") + g.title_en + "'s set is not at hand (ROSEGARDEN_SELFTEST_ROMS)"});
      continue;
    }
    auto c = std::make_unique<GameClip>();
    c->game = &g;
    c->set = set;
    all.push_back(std::move(c));
    step_of.push_back(step);
  }

  // 1. The credits on the test's own boards, side by side.
  const auto started = Clock::now();
  {
    std::vector<std::future<void>> f;
    for (auto &g : all)
      f.push_back(std::async(std::launch::async, [&g] {
        if (read_set(*g)) play_credit(*g);
      }));
    for (auto &x : f) x.get();
  }
  const double credits_s = since(started);

  // clip-pace's board: from power-on, run unpaced through its start-up (the recompiler makes its blocks there).
  GameClip *ibara = nullptr;
  for (auto &g : all)
    if (g->problem.empty() && std::string(g->game->id) == "ibara") ibara = g.get();
  std::unique_ptr<ibara::Machine> player;
  // As fast as it goes on one processor, at least 65%: a clip that gives way left the board 76 to 97% there (the
  // encoder's own threads keep a normal priority), one at a normal priority 41 to 46%: a processor shared.
  PacePairs at0{0, 0.65, {}}, at1{1, 0.95, {}}, at4{4, 0.85, {}};
  std::string one_processor = "?";
  std::string paced_priority = "?";
  bool paced_low = false;
  if (ibara) {
    player = std::make_unique<ibara::Machine>(ibara->roms, ibara::RtcTime{2026, 12, 18, 6, 12, 0, 0});
    player->set_cpu_timing(ibara::Machine::CpuTiming::cache);
    ibara::recomp::use_recompiler(*player);
    while (player->frame() < 900) player->run_frame();
  }

  // 2. The clips: one alone first, as the program makes one at a time and at its low priority (Ibara's, from its state:
  // the work a clip of a long credit does); then the rest at once, at a normal priority (ClipRequest::background), so a
  // PC busy with other work does not starve the group. The board's pace beside a clip is measured after (clip-pace).
  GameClip *const lead = ibara;
  const bool both = clip::system_encoder_built() && clip::free_encoder_built();
  const auto clips_started = Clock::now();
  for (int round = 0; round < 2; ++round) {
    std::vector<GameClip::Made *> started;
    for (auto &g : all) {
      if (!g->problem.empty() || (round == 0) != (g.get() == lead)) {
        if (!(round == 1 && g.get() == ibara && lead == ibara)) continue;
      }
      // Ibara's again in the second round: by the free encoder where both are built, and asked to fit in a third of
      // what a free Discord account takes (clip::kShareBytes: ten seconds of a thirty-second clip to post there).
      std::vector<std::pair<clip::EncoderKind, uint64_t>> kinds;
      if (round == 0 || g.get() != lead) kinds.push_back({clip::EncoderKind::kSystem, 0});
      if (round == 1 && both && g.get() == ibara) kinds.push_back({clip::EncoderKind::kFree, 0});
      if (round == 1 && g.get() == ibara) kinds.push_back({clip::EncoderKind::kSystem, kSmallBytes});
      for (const auto &[kind, max_bytes] : kinds) {
        GameClip::Made k;
        k.kind = kind;
        k.max_bytes = max_bytes;
        k.job = std::make_unique<ClipJob>();
        ClipRequest r;
        r.game = g->game;
        r.roms = g->roms;
        r.data_dir = data;
        r.encoder = kind;
        r.background = round == 0;
        r.max_bytes = max_bytes;
        const std::string id = g->game->id;
        if (id == "ibarablk") {
          // The present credit so far: its last ten seconds.
          r.replay = g->so_far;
          clip_last_seconds(r.replay.frames, static_cast<double>(kClipFrames) * clip::kRateDen / clip::kRateNum,
                            r.first, r.last);
        } else {
          r.replay = g->replay;
          r.first = kFirst;
          r.last = kLast;
          if (id == "ibara") r.state = g->state;
        }
        if (r.first != kFirst || r.last != kLast)
          g->problem = "clip_last_seconds gave frames " + std::to_string(r.first) + " to " + std::to_string(r.last);
        k.job->start(std::move(r));
        g->made.push_back(std::move(k));
      }
    }
    for (auto &g : all)
      for (auto &k : g->made)
        if (k.job->running()) started.push_back(&k);
    std::vector<std::future<void>> f;
    for (GameClip::Made *k : started) f.push_back(std::async(std::launch::async, [k] { wait_for(*k); }));
    for (auto &x : f) x.get();
  }
  const double clips_s = since(clips_started);

  // clip-pace: the board alone, beside a clip, and alone again, in turns of half a second, so that whatever else the
  // computer does weighs on both alike (one long turn of each did not: a gate's other groups and builds come and go).
  // Judged by the middle of the turns, three at least; while that is too slow, more of them, up to kPaceTurnsMost.
  // As fast as it goes, the process on one processor (OneProcessor) for the three turns.
  if (player) {
    const std::filesystem::path d4 = data / "pace";
    for (int round = 0; round < kPaceTurnsMost && !(at0.kept() && at1.kept() && at4.kept()); ++round) {
      for (PacePairs *at : {&at0, &at1, &at4}) {
        std::optional<OneProcessor> one;
        if (at->per == 0) {
          one.emplace();
          one_processor = one->where();
        }
        const double turn = at->per == 0 ? kFlatTurn : kPaceTurn;
        const auto never = [] { return false; };
        const Pace before = pace(*player, at->per, turn, never);
        ClipRequest r;
        r.game = ibara->game;
        r.roms = ibara->roms;
        r.data_dir = d4;
        r.encoder = clip::EncoderKind::kSystem;
        r.background = true;
        r.replay = ibara->replay;
        r.first = kFirst;
        r.last = kLast;
        r.state = ibara->state;
        ClipJob job;
        job.start(std::move(r));
        // Beside the clip once it writes: its board catches up from its state first, and the turn is to have the
        // encoder at work too (its own threads keep a normal priority). The board waits meanwhile.
        const auto w = Clock::now();
        while (job.running() && !job.writing() && since(w) < kCatchUpMost)
          std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const bool writing = job.running() && job.writing();
        const Pace beside = writing ? pace(*player, at->per, turn, [&] { return !job.running(); }) : Pace{};
        // Counted only when the clip wrote through the whole turn.
        const bool whole = writing && job.running() && beside.seconds >= 0.9 * turn;
        job.cancel();
        paced_priority = job.priority();
        // Every turn's clip made at the low priority, not the last one alone.
        paced_low = (round == 0 && at == &at0 ? true : paced_low) && job.lowered();
        if (job.state() == ClipJob::State::kFailed) at->why = job.detail();
        const Pace after = pace(*player, at->per, turn, never);
        if (whole)
          at->turns.push_back({(before.board_fps + after.board_fps) / 2, beside.board_fps});
        else
          ++at->dropped;
      }
    }
    std::filesystem::remove_all(d4, ec);
  }
  player.reset();

  // 3. Each read back and checked, side by side.
  {
    std::vector<std::future<void>> f;
    for (auto &g : all)
      for (auto &k : g->made)
        f.push_back(std::async(std::launch::async, [&g, &k] { check_clip(*g, k); }));
    for (auto &x : f) x.get();
  }
  for (size_t i = 0; i < all.size(); ++i) {
    GameClip &g = *all[i];
    SelftestLog::Step step{step_of[i], false, "", ""};
    if (!g.problem.empty()) {
      step.note = g.problem;
      log.steps.push_back(step);
      continue;
    }
    bool ok = !g.made.empty();
    std::string note = std::string(g.game->title_en) + ", board frames " + std::to_string(kFirst) + " to " +
                       std::to_string(kLast) + " of a credit of " + std::to_string(kRecorded) + " (" +
                       (std::string(g.game->id) == "ibara"      ? "from a state at frame " + std::to_string(kStateAt)
                        : std::string(g.game->id) == "ibarablk" ? "the present credit so far, its last ten seconds"
                                                                : "from power-on") +
                       ")";
    for (auto &k : g.made) {
      if (k.max_bytes) continue;  // clip-small's, below
      note += std::string("; ") + (k.kind == clip::EncoderKind::kSystem ? "" : "the free encoder: ");
      if (k.verdict.empty()) {
        note += k.note;
      } else {
        ok = false;
        note += "WRONG: " + k.verdict + (k.note.empty() ? "" : " (" + k.note + ")");
      }
    }
    if (!g.made.empty()) step.shot = sheet(log, g, g.made[0], step_of[i]);
    step.ok = ok;
    step.note = note;
    log.steps.push_back(step);
  }

  // clip-small: Ibara's clip asked to fit in a size; and one too long for its size, which fails at once.
  {
    SelftestLog::Step step{"clip-small", false, "", ""};
    GameClip::Made *small = nullptr;
    if (ibara)
      for (auto &k : ibara->made)
        if (k.max_bytes) small = &k;
    if (!ibara || !ibara->problem.empty() || !small) {
      step.note = ibara && !ibara->problem.empty() ? ibara->problem : "Ibara's set could not be played";
    } else {
      step.shot = sheet(log, *ibara, *small, step.name);
      // A thirty-second clip asked to fit in 1 MB: under the least rate, so it fails before the board runs.
      const std::filesystem::path d3 = options.data / "selftest-clip-small";
      std::filesystem::remove_all(d3, ec);
      ClipRequest r;
      r.game = ibara->game;
      r.roms = ibara->roms;
      r.replay = ibara->replay;
      r.first = kLast + 1 - 3 * kClipFrames;
      r.last = kLast;
      r.data_dir = d3;
      r.max_bytes = 1'000'000;
      ClipJob job;
      job.start(std::move(r));
      while (job.running()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
      std::string left;
      const bool none = no_files_left(clips_dir(d3, "ibara"), left);
      const bool refused = job.state() == ClipJob::State::kFailed && job.board_frames() == 0 && !job.disk_full() &&
                           job.error() == format(tr(S::kClipTooBig), {"1"}) && none;
      step.ok = small->verdict.empty() && refused;
      step.note = std::string(step.ok ? "" : "WRONG: ") + "Ibara's clip asked to fit in " +
                  std::to_string(kSmallBytes) + " bytes (a third of a free Discord account's " +
                  std::to_string(clip::kShareBytes) + ": ten seconds of a thirty-second clip): " +
                  (small->verdict.empty() ? small->note
                                          : "WRONG: " + small->verdict + (small->note.empty() ? "" : " (" + small->note + ")")) +
                  "; thirty seconds asked to fit in 1 MB " +
                  (refused ? "refused at once" : "NOT refused at once (" + std::to_string(job.board_frames()) +
                                                     " board frames run, ended " +
                                                     (job.state() == ClipJob::State::kFailed ? "failed" : "otherwise") + ")") +
                  ", telling the player \"" + job.error() + "\" (" + job.detail() + "); " +
                  (none ? "nothing left in clips/" : "LEFT in clips/: " + left);
    }
    log.steps.push_back(step);
  }

  // clip-pace.
  {
    SelftestLog::Step step{"clip-pace", false, "", ""};
    if (!ibara) {
      step.note = "Ibara's set could not be played";
    } else {
      // The clip's thread runs below a normal one, as the system reports it, and beside it the board keeps its pace: at
      // its own (one frame a tick), and at the work of a computer four times slower (four), where the clock is the
      // measure: the thread's CPU time does not grow while the clip's threads keep the board waiting for a core.
      // And as fast as it goes on one processor, where only a clip that gives way leaves it its pace.
      step.ok = paced_low && at0.kept() && at1.kept() && at4.kept();
      step.note = std::string(step.ok ? "" : "SLOWED: ") + "a board on the player's thread, paced at 60.024 Hz, alone and "
                  "beside " + ibara->game->title_en + "'s clip in turns of " + fixed(kPaceTurn, 1) + " s; the clip made at " +
                  paced_priority + (paced_low ? "" : " (NOT LOWER)") + "; " + at1.text() + "; " + at4.text() + "; " +
                  at0.text() + " (" + one_processor + ", turns of " + fixed(kFlatTurn, 2) + " s)" +
                  ". The credits before took " + fixed(credits_s, 1) + " s, all the clips " + fixed(clips_s, 1) + " s; " +
                  std::to_string(std::thread::hardware_concurrency()) + " logical cores" + load_note();
    }
    log.steps.push_back(step);
  }

  // clip-disk-full and clip-cancel: Ibara's clip from its state again.
  {
    SelftestLog::Step full{"clip-disk-full", false, "", ""}, stop{"clip-cancel", false, "", ""};
    if (!ibara) {
      full.note = stop.note = "Ibara's set could not be played";
    } else {
      const std::filesystem::path d2 = options.data / "selftest-clip-full";
      std::filesystem::remove_all(d2, ec);
      auto request = [&] {
        ClipRequest r;
        r.game = ibara->game;
        r.roms = ibara->roms;
        r.replay = ibara->replay;
        r.first = kFirst;
        r.last = kLast;
        r.state = ibara->state;
        r.data_dir = d2;
        r.background = false;  // what these check is not its priority: a busy PC does not starve them
        return r;
      };
      ClipJob::pretend_free_space(uint64_t{3} << 20);
      ClipJob job;
      job.start(request());
      while (job.running()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
      ClipJob::pretend_free_space(std::nullopt);
      std::string left;
      const bool none = no_files_left(clips_dir(d2, "ibara"), left);
      const std::string mb = std::to_string((job.space_needed() + (1u << 20) - 1) >> 20);
      full.ok = job.state() == ClipJob::State::kFailed && job.disk_full() && none &&
                job.error().find(mb) != std::string::npos && job.error().find(" 3 ") != std::string::npos;
      full.note = std::string(full.ok ? "" : "WRONG: ") + "with 3 MB free the clip ended " +
                  (job.state() == ClipJob::State::kFailed ? "failed" : "NOT failed") +
                  (job.disk_full() ? ", the disk full" : ", NOT as a full disk") + ", telling the player \"" +
                  job.error() + "\" (" + job.detail() + "); " +
                  (none ? "nothing left in clips/" : "LEFT in clips/: " + left);

      // Stopped once it writes, a second into the clip. Given up only when it made no progress for a minute (a busy PC
      // slows it, it does not stop it).
      ClipJob job2;
      job2.start(request());
      auto moved = Clock::now();
      float last = -1;
      while (job2.running() && (!job2.writing() || job2.progress() < 0.45f) && since(moved) < 60) {
        if (job2.progress() != last) {
          last = job2.progress();
          moved = Clock::now();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      const bool was_writing = job2.writing() && job2.running();
      const float at = job2.progress();
      job2.cancel();
      left.clear();
      const bool none2 = no_files_left(clips_dir(d2, "ibara"), left);
      stop.ok = was_writing && job2.state() == ClipJob::State::kCancelled && none2;
      stop.note = std::string(stop.ok ? "" : "WRONG: ") + "stopped " + (was_writing ? "while writing" : "NOT while writing") +
                  " at " + fixed(at * 100, 0) + "%: it ended " +
                  (job2.state() == ClipJob::State::kCancelled ? "cancelled" : "NOT cancelled") + "; " +
                  (none2 ? "nothing left in clips/" : "LEFT in clips/: " + left);
    }
    log.steps.push_back(full);
    log.steps.push_back(stop);
  }
}

// Its group, registered for run_selftest (selftest_groups.h).
namespace {
[[maybe_unused]] const bool kGroup = selftest_group("clip", 450, [](SelftestRun &r) { clip_selftests(r.log, r.options); });
}  // namespace

}  // namespace rg
