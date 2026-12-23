// Clips: a stretch of a credit as a video file with its sound, to post (docs/notes/findings.md, "Clips"). Nothing is
// recorded while the player plays: a replay is exact, so a clip is the stretch played again on a board of its own, on
// a worker thread at low priority, and written out as it goes. This is the engine; nothing here is drawn.
//
//   {data}/<game id>/clips/<game id>-YYYYMMDD-HHMMSS.mp4     (.webm where the system has no encoder of its own)
//
// The picture is the board's, upright, three times its size with hard edges (720 x 960), at the board's own 60.024
// frames a second; the sound is the board's, amplified as the program plays it at full volume, at 48 kHz. Frame i of
// the clip is the picture the board drew in frame `first + i`, shown from the end of that frame, and the sound from
// that moment on goes with it, so the two are in step to the end.
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "clip_codec.h"
#include "games.h"
#include "replay.h"
#include "roms.h"

namespace rg {

struct ClipRequest {
  const GameDesc *game = nullptr;
  ibara::Roms roms;  // the game's set (the job keeps its own copy)
  // The credit: a finished replay, or the present credit's recording so far (a button still held is let go after its
  // last frame).
  Replay replay;
  // The board's frames whose pictures the clip shows (Machine::frame() after each), both included; `last` at most the
  // recording's frames.
  uint64_t first = 0, last = 0;
  // A state of the same credit (Machine::save_state) taken before `first`: the board starts there instead of at
  // power-on, so the last seconds of a long credit need not play all of it again. Empty: from power-on.
  std::vector<uint8_t> state;
  std::filesystem::path data_dir;
  // The system's own encoder where there is one, else the free one; or the free one where it is built.
  clip::EncoderKind encoder = clip::EncoderKind::kSystem;
  bool recompiler = true;  // run the board on the recompiler where the system allows it (it computes the same)
  // The worker lowers its priority below every normal thread's. The self-test alone says no, for the clips it only
  // reads back, so a PC busy with other work does not starve them (clip-pace's clip keeps the program's way).
  bool background = true;
  // The most the finished file may weigh, bytes (clip::kShareBytes: one to post on Discord); 0: no limit, the picture
  // at clip::kVideoBitrate. The picture's rate is chosen to fit (clip::video_bitrate_for); a file that still comes out
  // heavier is made once more at a rate cut by as much, and fails if it still does not fit, as it does at once when
  // the clip is too long for the size at the least rate (kMinVideoBitrate).
  uint64_t max_bytes = 0;
};

// The frames of the last `seconds` of a recording of `frames` frames.
void clip_last_seconds(uint64_t frames, double seconds, uint64_t &first, uint64_t &last);

// {data}/<game id>/clips.
std::filesystem::path clips_dir(const std::filesystem::path &data_dir, const std::string &game_id);

// The board's picture (Machine::screen, 320 x 240 on its side) turned upright, 240 x 320, as the player sees it.
void upright_picture(const std::vector<uint32_t> &screen, std::vector<uint32_t> &out);

class ClipJob {
 public:
  enum class State { kIdle, kRunning, kDone, kFailed, kCancelled };

  ClipJob() = default;
  ClipJob(const ClipJob &) = delete;
  ClipJob &operator=(const ClipJob &) = delete;
  ~ClipJob() { cancel(); }

  // Starts making a clip. False (and nothing started) while one is being made.
  bool start(ClipRequest request);
  // Stops it and waits for it; what it had written is removed.
  void cancel();
  State state() const { return state_.load(std::memory_order_acquire); }
  bool running() const { return state() == State::kRunning; }
  // 0..1: of all the frames the board runs for it, how many it has run (a clip made a second time to fit its size,
  // ClipRequest::max_bytes, starts again from 0).
  float progress() const;
  // The board has reached the clip's first frame: the file is being written.
  bool writing() const { return writing_.load(); }

  // Once done (kDone): the file. Once failed: what to tell the player, in their language, and the same in English for
  // the log, and whether the disk was full.
  const std::filesystem::path &file() const { return file_; }
  const std::string &error() const { return error_; }
  const std::string &detail() const { return detail_; }
  bool disk_full() const { return disk_full_; }
  // What encoded it ("H.264 + AAC in MP4 (VideoToolbox, AudioToolbox)").
  const std::string &encoder() const { return encoder_; }
  // Measured: the wall time it took, and of it the time before its first frame (the board catching up).
  double seconds() const { return seconds_; }
  double catch_up_seconds() const { return catch_up_seconds_; }
  uint64_t board_frames() const { return frames_run_; }
  // The space it asked for before it began, bytes.
  uint64_t space_needed() const { return needed_; }
  // The picture's bitrate it was made at last (bits a second), and how many times it was made (2: the first came out
  // over ClipRequest::max_bytes).
  int video_bitrate() const { return video_bitrate_; }
  int attempts() const { return attempts_; }
  // Its thread's priority as the system reported it once lowered, and whether it is below a normal thread's.
  const std::string &priority() const { return priority_; }
  bool lowered() const { return lowered_; }

  // The self-test's: the free space the next job sees, instead of the disk's (none: the disk's).
  static void pretend_free_space(std::optional<uint64_t> bytes);

 private:
  void run(ClipRequest request);
  void fail(std::string player, std::string log, bool disk_full = false);
  std::thread thread_;
  std::atomic<State> state_{State::kIdle};
  std::atomic<bool> cancel_{false}, writing_{false};
  std::atomic<uint64_t> done_{0}, total_{1};
  std::filesystem::path file_;
  std::string error_, detail_, encoder_, priority_;
  bool disk_full_ = false, lowered_ = false;
  double seconds_ = 0, catch_up_seconds_ = 0;
  uint64_t frames_run_ = 0, needed_ = 0;
  int video_bitrate_ = 0, attempts_ = 0;
};

}  // namespace rg
