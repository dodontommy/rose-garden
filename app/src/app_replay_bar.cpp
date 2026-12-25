// Going about a replay (app.h, "Going about a replay"): its seek, the bar along the foot of the screen, the keys, the pad
// and the mouse that move it, and the marks the replays page offers to start at.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "app.h"
#include "app_parts.h"
#include "hud.h"
#include "replay_marks_of.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

using namespace app_parts;

namespace {

constexpr float kBarFor = 3.0f;        // seconds the bar stays after the last touch
constexpr float kBarFade = 0.35f;      // and takes to go
constexpr float kBarIn = 0.15f;        // and to come
constexpr float kLabelFor = 2.6f;      // seconds a mark's name stays on it
constexpr float kRepeatAfter = 0.40f;  // a held direction repeats after this
constexpr float kRepeatEvery = 0.08f;  // and then this often,
constexpr float kFasterAfter = 1.6f;   // by three steps a time once held this long,
constexpr float kFastestAfter = 3.2f;  // and by six once held this long
constexpr float kSettle = 0.12f;       // a place stepped to is gone to this long after the key is let go

// The pad's direction held, left or right: the d-pad or the left stick past half its travel.
int pad_across(SDL_Gamepad *pad) {
  if (!pad) return 0;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) return -1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) return 1;
  const int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  constexpr int kOn = 16384;
  if (std::abs(x) > std::abs(y) && x < -kOn) return -1;
  if (std::abs(x) > std::abs(y) && x > kOn) return 1;
  return 0;
}

}  // namespace

void App::open_seek(const Replay &r, const std::filesystem::path &file) {
  if (replay_seek_ && seek_file_ == file) return;  // the same replay again: every place it reached is still there
  close_seek();
  // Under the self-test only the groups of the bar get one: a worker playing every replay watched would load the
  // whole run (many groups at once each watch replays) and change the other groups' timing.
  if (selftest_mode() && !seek_in_selftest()) return;
  ReplaySeek::Options o;
  o.replay_file = file;
  // Under the self-test many groups run at once, and a low thread waits for all of them (replay_seek.h).
  o.background = !selftest_mode();
  // And a budget of their own: many starts at once each watch a replay, so a quarter of the PC's memory apiece is too
  // much there; the self-test's credits (a few minutes each) fit in it unthinned.
  if (selftest_mode()) o.budget = size_t{384} << 20;
  try {
    replay_seek_ = std::make_unique<ReplaySeek>(r, machine_->roms(), o);
    seek_file_ = file;
    runlog::line("replay seek opened: " + runlog::shown(file));
  } catch (const std::exception &e) {
    // Without it the replay plays as before, from its start to its end.
    warn(std::string("the replay's places cannot be gone to: ") + e.what());
    replay_seek_.reset();
    seek_file_.clear();
  }
}

void App::close_seek() {
  if (!replay_seek_) return;
  replay_seek_.reset();  // its thread stops within a frame and its states go
  seek_file_.clear();
}

std::vector<ReplayMark> App::seek_marks() const {
  return replay_seek_ ? replay_marks(replay_seek_->moments()) : std::vector<ReplayMark>{};
}

uint64_t App::bar_base() const {
  if (bar_.has_target) return bar_.target;
  return machine_ ? machine_->frame() : 0;
}

void App::bar_show() {
  const float now = ui_now();
  if (bar_alpha() <= 0) bar_.shown_at = now;
  bar_.until = now + kBarFor;
  poke();
}

float App::bar_alpha() const {
  if (!player_) return 0;
  const float now = ui_now();
  const bool busy = bar_.has_target || bar_.dragging || bar_.key_left || bar_.key_right || bar_.pad_held || fast_;
  const float in = std::clamp((now - bar_.shown_at) / kBarIn, 0.0f, 1.0f);
  if (busy || now < bar_.until) return now >= bar_.shown_at ? in : 0.0f;
  return std::clamp(1 - (now - bar_.until) / kBarFade, 0.0f, 1.0f) * in;
}

void App::bar_go(uint64_t frame, bool commit) {
  if (!player_) return;
  if (!bar_.has_target) bar_.asked_from = machine_ ? machine_->frame() : 0;
  bar_.target = std::min(frame, player_->frames());
  bar_.has_target = true;
  bar_.committed = commit;
  bar_.shown_once = false;
  bar_show();
}

void App::bar_mark(int dir) {
  const std::vector<ReplayMark> marks = seek_marks();
  const int i = mark_from(marks, bar_base(), dir);
  bar_show();
  if (i < 0) {
    bar_.label = bar_no_mark(dir);
    bar_.label_bad = true;
    bar_.label_at = ui_now();
    audio_.ui(UiSound::kLocked);
    return;
  }
  const ReplayMark &m = marks[static_cast<size_t>(i)];
  bar_.label = replay_mark_name(m);
  bar_.label_bad = false;
  bar_.label_at = ui_now();
  bar_go(m.frame, true);
  audio_.ui(UiSound::kMove, dir > 0 ? 1.1f : 0.9f);
}

std::string App::bar_no_mark(int dir) const {
  // On, while the seeker has not yet played the replay to its end, there may be marks it has not found.
  return dir > 0 && replay_seek_ && !replay_seek_->done() ? tr(S::kBarNoMarkYet) : tr(S::kBarNoMark);
}

bool App::replay_bar_event(const SDL_Event &e) {
  if (!player_ || mode_ != Mode::kGame) return false;
  const float now = ui_now();
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
      const SDL_Scancode sc = e.key.scancode;
      bar_show();
      if (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_RIGHT) {
        if (e.key.repeat) return true;  // a held key repeats as the bar times it (replay_bar_tick)
        const int dir = sc == SDL_SCANCODE_RIGHT ? 1 : -1;
        (dir > 0 ? bar_.key_right : bar_.key_left) = true;
        const uint64_t base = bar_base();
        bar_go(dir > 0 ? base + kReplaySkip : base - std::min(base, kReplaySkip), false);
        bar_.held_since = now;
        bar_.next_repeat = now + kRepeatAfter;
        return true;
      }
      if (sc == SDL_SCANCODE_PAGEUP || sc == SDL_SCANCODE_PAGEDOWN) {
        if (!e.key.repeat) bar_mark(sc == SDL_SCANCODE_PAGEDOWN ? 1 : -1);
        return true;
      }
      return false;  // the pause menu, the speed keys, the screenshot: as in play
    }
    case SDL_EVENT_KEY_UP:
      if (e.key.scancode == SDL_SCANCODE_LEFT) bar_.key_left = false;
      if (e.key.scancode == SDL_SCANCODE_RIGHT) bar_.key_right = false;
      if (e.key.scancode == SDL_SCANCODE_LEFT || e.key.scancode == SDL_SCANCODE_RIGHT) bar_.settle_at = now + kSettle;
      return false;  // the input lets go of it too
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
      bar_show();
      const int b = e.gbutton.button;
      if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
        bar_mark(b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ? 1 : -1);
        return true;
      }
      if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT || b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) {
        return true;  // held and let go as the bar polls it (replay_bar_tick)
      }
      return false;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      SDL_Event c = e;
      SDL_ConvertEventToRenderCoordinates(renderer_, &c);
      const SDL_FPoint p = canvas_point(c.motion.x, c.motion.y);
      bar_show();
      if (!bar_.cursor) {
        SDL_ShowCursor();
        bar_.cursor = true;
      }
      const SDL_FRect t = ui_->replay_bar_track();
      bar_.hover = t.w > 0 && p.x >= t.x && p.x <= t.x + t.w && p.y >= t.y && p.y <= t.y + t.h;
      bar_.hover_x = p.x;
      bar_.hover_at = now;
      if (bar_.dragging && t.w > 0)
        bar_go(static_cast<uint64_t>(std::llround(std::clamp((p.x - t.x) / t.w, 0.0f, 1.0f) *
                                                  static_cast<double>(player_->frames()))),
               false);
      return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (e.button.button != SDL_BUTTON_LEFT) return true;
      SDL_Event c = e;
      SDL_ConvertEventToRenderCoordinates(renderer_, &c);
      const SDL_FPoint p = canvas_point(c.button.x, c.button.y);
      const bool was = bar_alpha() > 0.5f;
      bar_show();
      const SDL_FRect t = ui_->replay_bar_track();
      if (was && t.w > 0 && p.x >= t.x && p.x <= t.x + t.w && p.y >= t.y && p.y <= t.y + t.h) {
        bar_.dragging = true;
        bar_.hover_x = p.x;
        bar_go(static_cast<uint64_t>(std::llround(std::clamp((p.x - t.x) / t.w, 0.0f, 1.0f) *
                                                  static_cast<double>(player_->frames()))),
               false);
      }
      return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (e.button.button == SDL_BUTTON_LEFT && bar_.dragging) {
        bar_.dragging = false;
        bar_.committed = true;
      }
      return true;
    case SDL_EVENT_MOUSE_WHEEL: return true;
    default: return false;
  }
}

void App::replay_bar_tick() {
  if (!player_ || !machine_) return;
  const float now = ui_now();
  if (mode_ != Mode::kGame) {
    // Under the pause menu (or at the end) nothing is held; a place asked for waits for play to go on.
    bar_.key_left = bar_.key_right = false;
    bar_.pad_held = 0;
    if (bar_.dragging) bar_.committed = true;
    bar_.dragging = false;
    return;
  }
  if (fast_) bar_.until = std::max(bar_.until, now + 0.5f);  // shown while fast-forward is held
  int pad = 0;
  for (int p = 0; p < 2 && pad == 0; ++p) pad = pad_across(input_.pad(p));
  if (pad != bar_.pad_held) {
    bar_.pad_held = pad;
    if (pad != 0) {
      const uint64_t base = bar_base();
      bar_go(pad > 0 ? base + kReplaySkip : base - std::min(base, kReplaySkip), false);
      bar_.held_since = now;
      bar_.next_repeat = now + kRepeatAfter;
    } else {
      bar_.settle_at = now + kSettle;
    }
  }
  const int dir = bar_.key_right != bar_.key_left ? (bar_.key_right ? 1 : -1) : bar_.pad_held;
  if (dir != 0 && now >= bar_.next_repeat) {
    // Held: on by five seconds a step, then fifteen, then thirty.
    const float held = now - bar_.held_since;
    const uint64_t step = kReplaySkip * (held < kFasterAfter ? 1 : held < kFastestAfter ? 3 : 6);
    const uint64_t base = bar_base();
    bar_go(dir > 0 ? base + step : base - std::min(base, step), false);
    bar_.next_repeat = now + kRepeatEvery;
  }
  if (bar_.has_target && !bar_.committed && dir == 0 && !bar_.dragging && now >= bar_.settle_at) bar_.committed = true;
  if (bar_.has_target && bar_.committed && bar_.shown_once) bar_jump();
  // The pointer the bar showed goes again with it in full screen.
  if (bar_.cursor && bar_alpha() <= 0 && !bar_.dragging) {
    bar_.cursor = false;
    if (fullscreen_) SDL_HideCursor();
  }
}

bool App::bar_jump() {
  if (!replay_seek_ || !player_ || !machine_) {
    bar_.has_target = false;
    return false;
  }
  const uint64_t t = std::min(bar_.target, player_->frames());
  if (t == machine_->frame()) {
    bar_.has_target = false;  // there already
    return false;
  }
  // Not reached yet: it waits (the bar says so) and goes there once the worker has passed it; unless the worker has
  // stopped on a problem (it will never get there): then the bar says why and lets the place go.
  if (!replay_seek_->done() && replay_seek_->reached() <= t) {
    const std::string stopped = replay_seek_->problem();
    if (stopped.empty()) return false;
    warn("a replay's jump to frame " + std::to_string(t) + " cannot be made: " + stopped);
    bar_.label = fmt_one(tr(S::kBarJumpFailed), stopped);
    bar_.label_bad = true;
    bar_.label_at = ui_now();
    bar_.has_target = false;
    audio_.ui(UiSound::kLocked);
    return false;
  }
  const ReplaySeek::Seek s = replay_seek_->seek(t, *machine_, *player_);
  if (!s.ok) {
    if (!s.problem.empty()) {
      warn("a replay's jump to frame " + std::to_string(t) + " failed: " + s.problem);
      bar_.label = fmt_one(tr(S::kBarJumpFailed), s.problem);
      bar_.label_bad = true;
      bar_.label_at = ui_now();
      bar_.has_target = false;
      audio_.ui(UiSound::kLocked);
    }
    return false;
  }
  bar_.has_target = false;
  ++bar_.jumps;
  bar_.last_frame = t;
  bar_.last_seconds = s.seconds;
  // The board is somewhere else: what was read of it frame by frame goes, as after a state loaded.
  story_.state_loaded();
  gadgets_.reset(game_id(), opt_.data);
  ach_.forget();
  clip_states_from_board(nullptr, true);  // the clips' board in the background goes on from here (app_clips.cpp)
  ahead_shown_ = false;
  // The enemy bullets read of the place left are not here: forgotten, as load_state does, or the picture marks them
  // for a frame.
  const bool left_marks = bullet_marks_on() && !bullets_.marks(0).empty();
  bullets_.forget();
  paused_ahead_marks_.clear();
  paused_ahead_frame_ = ~uint64_t{0};
  update_picture();
  if (st_) {
    // What the self-test holds against the straight playback: the board, and the picture shown made from it.
    const std::vector<uint32_t> &src = machine_->screen();
    constexpr int SW = ibara::Machine::kScreenWidth;
    bool same = !upright_.empty();
    for (int y = 0; y < kGameHeight && same; ++y)
      for (int x = 0; x < kGameWidth && same; ++x)
        same = upright_[static_cast<size_t>(y) * kGameWidth + x] == src[static_cast<size_t>(x) * SW + (SW - 1 - y)];
    st_->jumps.push_back(
        {t, bar_.asked_from, machine_->frame(), machine_->ram_crc(), machine_->picture_crc(), same, s.seconds, left_marks, picture_marked_});
  }
  hud_ = find_hud(machine_->work_ram());
  audio_.clear();
  queued_avg_ = queue_target_;
  frame_credit_ = 0;
  last_tick_ns_ = SDL_GetTicksNS();
  pacer_.reset();
  bar_show();
  if (machine_->frame() >= player_->frames()) end_replay();
  return true;
}

ReplayBarView App::replay_bar_view() const {
  ReplayBarView v;
  if (!player_ || !machine_) return v;
  v.alpha = bar_alpha();
  v.frames = player_->frames();
  v.at = std::min(machine_->frame(), v.frames);
  v.reached = replay_seek_ ? (replay_seek_->done() ? v.frames : std::min(replay_seek_->reached(), v.frames)) : v.at;
  v.marks = seek_marks();
  v.has_target = bar_.has_target;
  v.target = bar_.target;
  v.waiting = bar_.has_target && bar_.committed && replay_seek_ && !replay_seek_->done() && replay_seek_->reached() <= bar_.target;
  const float since = ui_now() - bar_.label_at;
  v.label = bar_.label;
  v.label_bad = bar_.label_bad;
  v.label_alpha = since < kLabelFor ? 1.0f : std::clamp(1 - (since - kLabelFor) / 0.4f, 0.0f, 1.0f);
  v.hover = bar_.hover;
  v.hover_x = bar_.hover_x;
  v.dragging = bar_.dragging;
  // The first row names what the pointer is over while dragging, or when it moved since the last label was set (a
  // key's mark gone to is named even with the pointer left resting on the track).
  v.tip = bar_.dragging || (bar_.hover && (v.label.empty() || v.label_alpha <= 0.01f || bar_.hover_at >= bar_.label_at));
  v.device = ui_->pad_in_use() ? Device::kPad : Device::kKeyboard;  // the last of the keyboard and the pad pressed
  return v;
}

SDL_FPoint App::canvas_point(float x, float y) const {
  int w = 0, h = 0;
  if (!SDL_GetCurrentRenderOutputSize(renderer_, &w, &h) || w <= 0 || h <= 0 || canvas_w_ <= 0 || canvas_h_ <= 0 ||
      (w == canvas_w_ && h == canvas_h_))
    return {x, y};
  // As present() fits the canvas to the window (the self-test's, whose canvas is the display it pictures).
  const float s = std::min(static_cast<float>(w) / canvas_w_, static_cast<float>(h) / canvas_h_);
  return {(x - (w - canvas_w_ * s) / 2) / s, (y - (h - canvas_h_ * s) / 2) / s};
}

SDL_FPoint App::window_point(float x, float y) const {
  int w = 0, h = 0;
  float rx = x, ry = y;
  if (SDL_GetCurrentRenderOutputSize(renderer_, &w, &h) && w > 0 && h > 0 && canvas_w_ > 0 && canvas_h_ > 0 &&
      !(w == canvas_w_ && h == canvas_h_)) {
    const float s = std::min(static_cast<float>(w) / canvas_w_, static_cast<float>(h) / canvas_h_);
    rx = x * s + (w - canvas_w_ * s) / 2;
    ry = y * s + (h - canvas_h_ * s) / 2;
  }
  float wx = rx, wy = ry;
  SDL_RenderCoordinatesToWindow(renderer_, rx, ry, &wx, &wy);
  return {wx, wy};
}

void App::update_replay_marks() {
  if (!ui_ || ui_->page() != Page::kReplays || replays_.empty()) return;
  const int sel = std::clamp(ui_->selection(Page::kReplays), 0, static_cast<int>(replays_.size()) - 1);
  const ReplayEntry &e = replays_[static_cast<size_t>(sel)];
  const bool from_seek = replay_seek_ && seek_file_ == e.file && replay_seek_->moments_complete();
  // Looked at again when the selection moves, or when the seek just found the last of them.
  if (sel == sel_marks_for_ && (sel_marks_known_ || !from_seek)) return;
  sel_marks_for_ = sel;
  sel_marks_.clear();
  sel_marks_known_ = false;
  if (!e.problem.empty()) return;
  std::vector<Moment> moments;
  if (from_seek) {
    moments = replay_seek_->moments();
    sel_marks_known_ = true;
  } else {
    std::ifstream in(moments_file(e.file), std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    sel_marks_known_ = in.is_open() && parse_moments(text.str(), e.head.frames, moments);
  }
  if (sel_marks_known_) sel_marks_ = replay_marks(moments);
}

}  // namespace rg
