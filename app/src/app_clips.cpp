// The clip button (app.h, "Clips"): the last seconds of the credit or the replay shown saved as a video, made by the
// clip engine (clip.h) on a board of its own while play goes on. Nothing is recorded as the player plays beyond what
// the replay already keeps: the clip is the credit's recording played again from a state a board in the background
// kept (clip_shadow.h: the loop never takes one).
//
// A press asks for the frames up to the picture shown (Settings > Game: the clip's length and the most it may weigh).
// The request's copy of the ROM set (from the one start_game kept) is made on a worker thread, so the loop never waits
// for it; the job runs on its own low-priority thread. A press while one is being made waits its turn (kClipsWaiting at most). A note says a clip is
// being saved, a second that it is done or why not. In a replay the pause menu marks a stretch's start and end and
// saves it the same way. The pause menu's "Screenshots and clips" opens the game's folder, where both are kept.
#include <algorithm>
#include <chrono>
#include <cmath>

#include "app.h"
#include "run_log.h"
#include "utf8.h"

namespace rg {

namespace {

// A length of play as the menus show it: "1:23".
std::string at_time(uint64_t frame) { return shown_length(static_cast<double>(frame) * clip::kRateDen / clip::kRateNum); }

// Whole seconds in the frames first..last, as the notes say them (at least 1).
std::string seconds_of(uint64_t first, uint64_t last) {
  const double s = static_cast<double>(last - first + 1) * clip::kRateDen / clip::kRateNum;
  return std::to_string(std::max<long>(1, std::lround(s)));
}

}  // namespace

std::shared_ptr<const std::vector<uint8_t>> App::clip_state_before(uint64_t frame) const {
  // The latest state kept from before the frame: the board catches up from there. Before the board in the background
  // has begun, the state loaded is one.
  if (auto s = clip_shadow_.before(frame)) return s;
  return shadow_from_ && shadow_from_frame_ < frame ? shadow_from_ : nullptr;
}

void App::forget_clip_states() {
  // A board of another credit (powered on, a state loaded, a replay begun): the board in the background starts again
  // after its first frame.
  clip_shadow_.stop();
  shadow_pending_ = true;
  shadow_from_.reset();
  shadow_from_frame_ = 0;
  mark_in_ = mark_out_ = -1;
  mark_state_.reset();
}

void App::clip_states_from_board(const std::vector<uint8_t> *board_state, bool keep_marks) {
  const int64_t in = mark_in_, out = mark_out_;
  auto in_state = mark_state_;
  forget_clip_states();
  if (keep_marks) {
    mark_in_ = in, mark_out_ = out;
    mark_state_ = std::move(in_state);
  }
  // Without a state of the board as it is, the board in the background could not begin (keep_clip_state wants its first
  // frame to follow its start's), and every clip would catch up from power-on: one is taken here, a stall the move
  // itself already makes (a state loaded, frames played to the place), only when that board runs at all.
  if (!machine_ || !clip_roms_ || (st_ && !shadow_in_test_)) return;
  shadow_from_frame_ = machine_->frame();
  shadow_from_ = board_state && !board_state->empty() ? std::make_shared<const std::vector<uint8_t>>(*board_state)
                                                      : std::make_shared<const std::vector<uint8_t>>(machine_->save_state());
}

void App::keep_clip_state() {
  // The frame the board has just run, handed to the board in the background (clip_shadow.h): the buttons it held,
  // the recording's writes to work RAM before it, and its picture CRC at the frames a state is kept at. The loop's
  // part is these few bytes into a queue (clip_feed_ms_); the states are made on that board's thread.
  if (!machine_ || !clip_roms_ || (st_ && !shadow_in_test_)) return;
  const auto t0 = std::chrono::steady_clock::now();
  const uint64_t f = machine_->frame();
  const Replay &shown = player_ ? playing_full_ : rec_;
  if (shadow_pending_) {
    shadow_pending_ = false;
    const uint64_t from = shadow_from_ ? shadow_from_frame_ : 0;
    if (f == from + 1) {
      ClipShadow::Start s;
      s.roms = clip_roms_;
      s.clock = shown.clock;
      s.eeprom = shown.eeprom;
      s.timing = shown.cpu_timing;
      s.recompiler = engine_use_ == CpuEngineUse::kRecompiler;
      s.state = shadow_from_;
      s.frame = from;
      s.every = clip_state_every_;
      s.keep = kClipStatesKept;
      s.lower = shadow_lower_;
      clip_shadow_.start(std::move(s));
      // Once a credit: its own measure, apart from the frames'.
      shadow_start_ms_ = std::max(
          shadow_start_ms_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      shadow_poke_ = 0;
      while (shadow_poke_ < shown.pokes.size() && shown.pokes[shadow_poke_].frame <= from) ++shadow_poke_;
    } else {
      runlog::line("clip: no board in the background for this credit (its first frame here is " + std::to_string(f) +
                   ", not " + std::to_string(from + 1) + "); clips catch up from power-on");
    }
  }
  if (!clip_shadow_.running()) return;
  const auto t1 = std::chrono::steady_clock::now();
  uint32_t buttons = 0;
  for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b)
    if (machine_->button(static_cast<ibara::Button>(b))) buttons |= 1u << b;
  std::vector<ReplayPoke> pokes;
  for (; shadow_poke_ < shown.pokes.size() && shown.pokes[shadow_poke_].frame <= f; ++shadow_poke_)
    if (shown.pokes[shadow_poke_].frame == f) pokes.push_back(shown.pokes[shadow_poke_]);
  const bool check = clip_state_every_ && f % clip_state_every_ == 0;
  clip_shadow_.ran(f, buttons, std::move(pokes), check, check ? machine_->picture_crc() : 0);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
  clip_feed_ms_ = std::max(clip_feed_ms_, ms);
  if (check) clip_feed_state_ms_ = std::max(clip_feed_state_ms_, ms);
  clip_feed_total_ms_ += ms;
  ++clip_feed_frames_;
}

void App::clip_button() {
  if (!machine_ || !game_ || restart_.on) return;
  // The replay shown, or the credit played: from power-on to the picture on screen.
  const Replay &from = player_ ? playing_full_ : rec_;
  const uint64_t shown = std::min<uint64_t>(machine_->frame(), from.frames);
  if (shown < 1) {
    show_note(tr(S::kClipNothing));
    audio_.ui(UiSound::kLocked);
    return;
  }
  ClipAsk a;
  clip_last_seconds(shown, settings_.clip_seconds, a.first, a.last);
  a.replay = from;
  a.state = clip_state_before(a.first);
  const std::string seconds = seconds_of(a.first, a.last);
  runlog::line("clip: asked for frames " + std::to_string(a.first) + " to " + std::to_string(a.last) +
               (player_ ? " of the replay playing" : " of the credit") +
               (a.state ? ", from a state kept" : ", from power-on"));
  ask_clip(std::move(a), format(tr(S::kClipSaving), {seconds}));
}

bool App::ask_clip(ClipAsk a, const std::string &saying) {
  // The game's ROM set, copied as it was loaded (start_game); each job copies it on a worker thread.
  if (!clip_roms_ || clip_roms_game_ != game_) return false;
  a.game = game_;
  a.roms = clip_roms_;
  a.max_bytes = Settings::kClipSizes[std::clamp(settings_.clip_size, 0, 2)];
  const bool busy = clip_job_.running() || clip_prep_.valid() || !clip_reported_;
  if (busy) {
    if (clip_queue_.size() >= kClipsWaiting) {
      show_note(tr(S::kClipFull), 4.5f);
      audio_.ui(UiSound::kLocked);
      return false;
    }
    clip_queue_.push_back(std::move(a));
    show_note(format(tr(S::kClipQueued), {std::to_string(clip_queue_.size())}));
    audio_.ui(UiSound::kMove, 1.2f);
    return true;
  }
  clip_queue_.push_back(std::move(a));
  start_clip_prep();
  show_note(saying, 2.8f, true);
  audio_.ui(UiSound::kConfirm, 1.1f);
  return true;
}

void App::start_clip_prep() {
  if (clip_queue_.empty() || clip_prep_.valid()) return;
  ClipAsk a = std::move(clip_queue_.front());
  clip_queue_.pop_front();
  clip_running_ = ClipOutcome{};
  clip_running_.game = a.game ? a.game->id : "";
  clip_running_.first = a.first;
  clip_running_.last = a.last;
  clip_running_.from_state = a.state != nullptr;
  clip_reported_ = false;
  const bool background = clip_background_;
  clip_prep_ = std::async(std::launch::async, [a = std::move(a), data = opt_.data, background]() mutable {
    ClipRequest r;
    r.game = a.game;
    r.roms = *a.roms;
    r.replay = std::move(a.replay);
    r.first = a.first;
    r.last = a.last;
    if (a.state) r.state = *a.state;
    r.data_dir = data;
    r.max_bytes = a.max_bytes;
    r.background = background;
    return r;
  });
}

size_t App::clips_to_go() const {
  const bool making = clip_job_.running() || clip_prep_.valid() || !clip_reported_;
  return (making ? 1 : 0) + clip_queue_.size();
}

bool App::clips_hold_quit() {
  const size_t n = clips_to_go();
  if (n == 0 || (selftest_mode() && !clip_quit_test_)) return false;
  if (clip_quit_wait_) {
    // Asked again: at once. The clip being made is cancelled (ClipJob removes what it wrote), those waiting dropped.
    runlog::line("quit: asked again while the clips were made: " + std::to_string(n) + " not saved");
    return false;
  }
  clip_quit_wait_ = true;
  runlog::line("quit: put off until " + std::to_string(n) + " clip(s) are saved");
  show_note(format(tr(S::kClipQuitWait), {std::to_string(n)}), 3600.0f, true);
  return true;
}

float App::note_clear_of_gadgets(const SDL_FRect &plate, int w, int h, float u) const {
  // The gadgets left of the game (gadgets_, as render() drew them on the canvas), in the window's pixels.
  if (canvas_w_ <= 0 || canvas_h_ <= 0) return plate.y;
  const float s = std::min(static_cast<float>(w) / static_cast<float>(canvas_w_),
                           static_cast<float>(h) / static_cast<float>(canvas_h_));
  const float ox = (static_cast<float>(w) - static_cast<float>(canvas_w_) * s) / 2;
  const float oy = (static_cast<float>(h) - static_cast<float>(canvas_h_) * s) / 2;
  const GadgetPlan &p = gadgets_.last_plan();
  if (p.bands || p.off != GadgetPlan::Off::kNone) return plate.y;
  float top = static_cast<float>(h), foot = 0;
  for (const SDL_FRect &b : p.boxes()) {
    if (b.w <= 0 || b.h <= 0) continue;
    const float x0 = ox + b.x * s, x1 = ox + (b.x + b.w) * s;
    if (x1 <= plate.x || x0 >= plate.x + plate.w) continue;  // not under the plate's columns
    top = std::min(top, oy + b.y * s);
    foot = std::max(foot, oy + (b.y + b.h) * s);
  }
  if (foot <= 0) return plate.y;                 // none there
  const float gap = 16 * u;
  if (plate.y >= foot + gap) return plate.y;     // below them, at the screen's foot
  // Above them, at the screen's top, where the marks over play stand when there are any (render()): only without them.
  const bool marks = player_ || fast_ || slow_ || stepping_ || rec_.casual || rank_note_on();
  if (!marks && 36 * u + plate.h + gap <= top) return std::round(36 * u);
  // Lower, nearer the screen's foot and the gadgets, where that clears them (a replay's three-line note).
  const float low = std::floor(static_cast<float>(h) - 16 * u - plate.h);
  if (low >= foot + gap / 2) return low;
  return plate.y;                                // no room either side: at the foot, as before
}

void App::collect_clips() {
  if (clip_quit_wait_) {
    // Quitting put off: once all are saved (and the last one said, a loop before), the program closes.
    if (clips_to_go() == 0) {
      quit_ = true;
    } else if (static_cast<double>(SDL_GetTicksNS() - note_ns_) / 1e9 >= note_for_) {
      show_note(format(tr(S::kClipQuitWait), {std::to_string(clips_to_go())}), 3600.0f, true);
    }
  }
  if (clip_prep_.valid() && clip_prep_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    clip_job_.start(clip_prep_.get());
  }
  if (!clip_reported_ && !clip_prep_.valid() && !clip_job_.running()) {
    clip_reported_ = true;
    ClipOutcome &o = clip_running_;
    o.seconds = clip_job_.seconds();
    if (clip_job_.state() == ClipJob::State::kDone) {
      o.ok = true;
      o.file = clip_job_.file();
      runlog::line("clip: saved " + runlog::shown(o.file) + " (" + clip_job_.encoder() + ", made in " +
                   std::to_string(static_cast<int>(std::lround(o.seconds))) + " s)");
      show_note(format(tr(S::kClipDone), {path_to_utf8(o.file.filename())}), 4.0f);
      audio_.ui(UiSound::kConfirm, 1.35f);
    } else if (clip_job_.state() == ClipJob::State::kFailed) {
      o.error = clip_job_.error();
      o.detail = clip_job_.detail();
      // The engine's sentence says why (the disk full and by how much, no encoder): the note gives it time to be read.
      show_note(format(tr(S::kClipNotSaved), {o.error}), 7.0f);
      audio_.ui(UiSound::kLocked);
    }
    o.note = note_;
    clip_outcomes_.push_back(o);
  }
  if (clip_reported_ && !clip_prep_.valid() && !clip_queue_.empty()) start_clip_prep();
}

void App::clip_mark() {
  if (!player_ || !machine_ || !game_) return;
  const uint64_t f = machine_->frame();
  if (mark_in_ < 0) {
    // The stretch's start: the picture shown now. The replay plays on to its end.
    mark_in_ = static_cast<int64_t>(std::max<uint64_t>(1, f));
    mark_state_ = clip_state_before(static_cast<uint64_t>(mark_in_));
    show_note(format(tr(S::kClipMarkedStart), {at_time(static_cast<uint64_t>(mark_in_))}));
    ui_->actions.push_back(Action::kResume);
    return;
  }
  if (mark_out_ < 0) {
    if (f < static_cast<uint64_t>(mark_in_) + 60) {
      show_note(tr(S::kClipShort));
      audio_.ui(UiSound::kLocked);
      return;
    }
    mark_out_ = static_cast<int64_t>(f);
    show_note(format(tr(S::kClipMarkedEnd), {at_time(f), seconds_of(static_cast<uint64_t>(mark_in_), f)}));
    return;
  }
  ClipAsk a;
  a.replay = playing_full_;
  a.first = static_cast<uint64_t>(mark_in_);
  a.last = std::min<uint64_t>(static_cast<uint64_t>(mark_out_), playing_full_.frames);
  // The state kept before the start when it was marked, or (the board in the background was behind then) one kept since.
  a.state = mark_state_ ? mark_state_ : clip_state_before(a.first);
  const std::string seconds = seconds_of(a.first, a.last);
  runlog::line("clip: asked for the marked frames " + std::to_string(a.first) + " to " + std::to_string(a.last) +
               " of the replay playing");
  if (ask_clip(std::move(a), format(tr(S::kClipSavingMarked), {seconds}))) clip_clear_marks();
}

void App::clip_clear_marks() {
  mark_in_ = mark_out_ = -1;
  mark_state_.reset();
}

void App::open_media_folder() {
  // The game's own folder: its screenshots/ and clips/ side by side (made now if this is the first time).
  if (!game_) return;
  const std::filesystem::path dir = game_dir(opt_.data, game_id());
  std::error_code ec;
  std::filesystem::create_directories(dir / "screenshots", ec);
  std::filesystem::create_directories(clips_dir(opt_.data, game_id()), ec);
  media_opened_ = dir;
  if (selftest_mode()) return;  // a person is using the computer: no window of the system's is opened
  std::string url = "file:///" + path_to_utf8(dir);
  std::replace(url.begin(), url.end(), '\\', '/');
  if (!SDL_OpenURL(url.c_str())) {
    runlog::warn(std::string("cannot open the folder of screenshots and clips: ") + SDL_GetError());
    ui_->toast(format(tr(S::kMediaFailed), {path_to_utf8(dir)}));
    audio_.ui(UiSound::kLocked);
  }
}

}  // namespace rg
