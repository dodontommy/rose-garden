// The clip button's self-test (app_clips.cpp): the groups `clip-button` (Ibara), `clip-button-blk` and
// `clip-button-pink` (each other game's where ROSEGARDEN_SELFTEST_ROMS holds its set, else its steps reported skipped).
// Each is one start of the program on a folder of its own:
//
//   - Ibara only: Settings > Game, the clip's length set to 15 seconds and its size to 10 MB with the menus' keys, both
//     read back from settings.toml, pictured in English and Japanese (and 60 seconds, which do not fit in 10 MB).
//   - A credit from Play with scenarios/long-play.toml's presses, pressed by the program frame by frame, run fast where
//     nothing is looked at (fast-forward does not change what the board computes).
//   - Ibara only: paused, the button pressed with a disk pretended full: the note says why (the engine's sentence),
//     pictured over the pause menu; the pause menu's "Screenshots and clips" opens the game's folder.
//   - In play the keyboard's clip key: a clip of the seconds before the picture shown, read back by the system's own
//     player (or the test's WebM reader): its frames, its size, its first and last picture against the board's.
//     Ibara: then three more presses (the pad's touchpad, the key, the pad) wait in the queue and a fifth is refused;
//     the first waiting is made after the first clip (the other two are dropped by the test, to keep the group short).
//   - The credit's frames, RAM and picture CRCs after each, against a board on a thread of the test's that plays the
//     same presses from the same power-on and never had a clip: the same. The board in the background that keeps the
//     clips' states (clip_shadow.h) kept step with it, and handing it each frame cost the loop next to nothing.
//   - Its replay, from the Replays page's action: the pad's touchpad in play there (the machine held still while the pad
//     is pressed, so the frame it is pressed at is known), a clip of the replay's last seconds, after a jump back on
//     the replay's bar (the board in the background starts again from the place jumped to and keeps step); Ibara also
//     marks a stretch from the pause menu, start and end, and saves it.
//   - Ibara only: the replay taken over (Practice from here), then Start again: no state kept of the replay or of the
//     first try is handed to a clip of the second, and the board in the background starts from the practice's start.
//   - Ibara only, last: the window closed while one more clip is made: the program stays open, a note says it closes
//     once the clip is saved; it is saved, then the program closes, the clip kept.
//
// The notes and the settings are pictured in both languages, English left and Japanese right. The clips past the one
// asked for by the Settings page's length are 3 seconds long (set by the test) so the group stays short; they are made
// at the program's normal priority (ClipRequest::background false), as the clip group's: a computer busy with the other
// groups does not starve the clips the test reads back.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <sstream>

#include "app.h"
#include "clip.h"
#include "clip_codec.h"
#include "machine_engine.h"
#include "practice_state.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using selftest::push_key;

// 80-83: the museum screen's, 84-86: the rank screen's, 87: the bullets screen's, 90-92: the paths' and the log's,
// 93-95: the practice screen's, 96-98: the replay screen's, 99-101: the challenges'. Apart from those, which other tasks
// add to one after another.
constexpr int kClipButtonPhase = 110, kClipButtonBlkPhase = 111, kClipButtonPinkPhase = 112;
constexpr uint64_t kShortSeconds = 3;  // the length the test sets for the clips after the first
constexpr int kNear = 2;               // the board's frames either side of a picture checked, kept too

using Pictures = std::map<uint64_t, std::vector<uint32_t>>;  // upright board pictures by frame

// What the start's script and the board's hooks share.
struct ClipProbe {
  int phase = 0;
  bool ibara = false;
  uint64_t coin = 0;  // the frame the coin goes in (0: not planned yet)
  bool driving = false;
  // The plan, from the coin: the pause (Ibara), the clip in play, the credit's end compared with the reference board,
  // a replay's marks (Ibara) and the clip pressed in the replay.
  uint64_t pause_at = 0, clip_at = 0, end = 0, mark_in = 0, mark_out = 0, replay_clip_at = 0;
  bool recording = true;                     // the credit's CRCs are noted (to `end`)
  std::vector<std::array<uint32_t, 2>> crc;  // by frame: the RAM's and the picture's
  Pictures live, replay;                     // wanted (empty until the frame has run)
  std::future<std::vector<std::array<uint32_t, 2>>> reference;
  size_t outcomes_before = 0;  // clip_outcomes_ when a stage began
  uint64_t note_ns = 0;        // the note's time when a press was made (a press shows a note)
  uint64_t pressed_at = 0;     // the board's frame then
  uint64_t wait_from = 0;      // when a wait by the clock began (SDL_GetTicksNS)
  // The board in the background (clip_shadow.h) as the credit ended, and the loop's longest part in it.
  bool shadow_lost = true;
  size_t shadow_made = 0;
  uint64_t shadow_at = 0;
  double shadow_save_ms = 0, feed_ms = 0, feed_state_ms = 0, feed_mean_ms = 0, start_ms = 0;
  uint64_t needed_mb = 0;  // the room the failed clip asked for (its sentence, pictured in play too)
  // What each step saw along the way, and whether it was right.
  std::string play_note, queue_note, marks_note, replay_note;
  bool play_ok = false, queue_ok = false, marks_ok = false, replay_ok = false;
  // The replay's jump back on its bar before its clip: where to, and the bar's jumps before it.
  uint64_t jump_to = 0, jumps_before = 0;
  // clip-button-practice (Ibara): the replay taken over, then Start again.
  std::string practice_note;
  bool practice_ok = false;
  // clip-button-quit (Ibara): the window closed while a clip was made; the clip saved before the program closed.
  std::string quit_note;
  bool quit_ok = false, quit_seen = false;
  std::filesystem::path quit_file;
};

std::shared_ptr<ClipProbe> g_clip;  // the start's own (one start at a time)

std::string fixed(double v, int decimals) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", decimals, v);
  return b;
}

// The mean difference a channel (0-255) between a decoded 720 x 960 picture (each board pixel's block read at its
// middle) and the board's upright picture.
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

// The mean difference a channel between two of the board's pictures.
double board_difference(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) {
  double sum = 0;
  for (size_t i = 0; i < a.size() && i < b.size(); ++i)
    for (int c = 0; c < 24; c += 8)
      sum += std::abs(static_cast<int>((a[i] >> c) & 0xff) - static_cast<int>((b[i] >> c) & 0xff));
  return a.empty() ? 0 : sum / (static_cast<double>(a.size()) * 3.0);
}

// A clip file read back: its frames, its size and its first and last pictures against the board's. Returns what is
// wrong (empty: nothing); `note` says what was found.
std::string verify_clip(const std::filesystem::path &file, uint64_t first, uint64_t last, const Pictures &board,
                        uint64_t max_bytes, std::string &note) {
  std::string wrong;
  auto bad = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
  std::error_code ec;
  if (file.empty() || !std::filesystem::is_regular_file(file, ec)) return "no file";
  const int64_t n = static_cast<int64_t>(last - first + 1);
  const clip::Readback b = clip::read_clip(file, {0, n - 1});
  if (!b.problem.empty()) return "read back by " + b.reader + ": " + b.problem;
  if (b.frames != n) bad(std::to_string(b.frames) + " frames, not " + std::to_string(n));
  if (b.width != clip::kWidth || b.height != clip::kHeight)
    bad(std::to_string(b.width) + " x " + std::to_string(b.height) + ", not 720 x 960");
  const uint64_t bytes = std::filesystem::file_size(file, ec);
  if (max_bytes && bytes > max_bytes) bad(std::to_string(bytes) + " bytes, over the " + std::to_string(max_bytes) + " asked for");
  // Close to the board's own frame on the mean: the clip group's frames at 10 Mbit/s kept within 10 of 255 a channel,
  // but a clip's last picture over Ibara's busiest sea measured 11.09 here, so 15; a clip made to fit 10 MB is softer
  // (about 4 Mbit/s for 15 seconds), within 20 as clip-small's. Which frame it is, the nearer-than-its-neighbours test
  // tells (as the clip group's).
  const double most = max_bytes ? 20.0 : 15.0;
  std::string seen;
  for (const auto &[i, px] : b.pictures) {
    const uint64_t f = first + static_cast<uint64_t>(i);
    const auto at = board.find(f);
    if (at == board.end() || at->second.empty()) {
      bad("the board's frame " + std::to_string(f) + " was not kept");
      continue;
    }
    const double d = difference(px, at->second);
    seen += (seen.empty() ? "" : ", ") + std::string(i == 0 ? "first " : "last ") + fixed(d, 2);
    if (d > most) bad("its picture " + std::to_string(i) + " is " + fixed(d, 2) + " a channel from the board's frame " + std::to_string(f));
    for (int o = -kNear; o <= kNear; ++o) {
      const auto near = board.find(f + o);
      if (!o || near == board.end() || near->second.empty()) continue;
      if (board_difference(at->second, near->second) < 2 * d + 1.0) continue;  // the board hardly moved
      const double other = difference(px, near->second);
      if (other <= d)
        bad("its picture " + std::to_string(i) + " is nearer the board's frame " + std::to_string(f + o) + " (" +
            fixed(other, 2) + ") than its own " + std::to_string(f) + " (" + fixed(d, 2) + ")");
    }
  }
  if (b.pictures.size() != (n > 1 ? 2u : 1u)) bad(std::to_string(b.pictures.size()) + " pictures decoded");
  note = path_to_utf8(file.filename()) + ": " + std::to_string(b.frames) + " frames of " + std::to_string(b.width) + " x " +
         std::to_string(b.height) + " (board frames " + std::to_string(first) + " to " + std::to_string(last) + "), " +
         fixed(bytes / 1e6, 2) + " MB" + (max_bytes ? " of the " + std::to_string(max_bytes / 1'000'000) + " MB asked for" : "") +
         ", read back by " + b.reader + "; the pictures a mean " + seen + " a channel from the board's";
  return wrong;
}

// The board the test plays beside the program's: the same power-on and the same presses, no program around it.
std::vector<std::array<uint32_t, 2>> reference_frames(ibara::Roms roms, Replay head, uint64_t coin, uint64_t end) {
  std::vector<std::array<uint32_t, 2>> out(end + 1);
  ibara::Machine m(std::move(roms), head.clock);
  m.set_sound_recording(true);
  m.set_cpu_timing(head.cpu_timing);
  m.set_eeprom(head.eeprom);
  ibara::recomp::use_recompiler(m);
  while (m.frame() < end) {
    const uint64_t f = m.frame() + 1;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      m.set_button(button, f >= coin && long_play_held(button, f - coin));
    }
    m.run_frame();
    out[m.frame()] = {m.ram_crc(), m.picture_crc()};
  }
  return out;
}

void clip_button_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  std::error_code ec;
  const bool ibara = phase == kClipButtonPhase;
  const char *id = phase == kClipButtonBlkPhase ? "ibarablk" : phase == kClipButtonPinkPhase ? "pinkswts" : "ibara";
  const std::string pre = ibara ? "clip-button-" : phase == kClipButtonBlkPhase ? "clip-button-blk-" : "clip-button-pink-";
  std::vector<std::string> steps = {pre + "play", pre + "replay", pre + "same"};
  if (ibara)
    steps.insert(steps.end(), {pre + "settings", pre + "failure", pre + "folder", pre + "queue", pre + "marks", pre + "practice",
                                 pre + "quit"});
  Options o = options;
  if (!ibara) {
    const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
    const std::filesystem::path zip =
        roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip") : std::filesystem::path();
    if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
      for (const std::string &s : steps)
        log.steps.push_back({s, true, "",
                             zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                         : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms});
      return;
    }
    o.game.reset();
    o.play = id;
    o.roms = {{id, zip}};
  } else if (!options.game) {
    for (const std::string &s : steps) log.steps.push_back({s, false, "", "no ROM set given"});
    return;
  }
  // A folder of its own with the game's art (cut by the group before it), the guide done.
  const std::filesystem::path d = options.data / ("selftest-" + pre.substr(0, pre.size() - 1));
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
  const std::filesystem::path from =
      ibara ? first : options.data / (phase == kClipButtonBlkPhase ? "selftest-blk" : "selftest-pink");
  for (const auto &f : std::filesystem::directory_iterator(game_dir(from, id) / "cache", ec))
    std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
  Settings set;
  set.first_run_done = true;
  save_settings(d, set);
  o.selftest_phase = phase;
  o.log = &log;
  o.data = d;
  const size_t before = log.steps.size();
  {
    App app(std::move(o));
    app.run();
  }
  // clip-button-quit: the program has closed; the clip it waited for is still there (not cancelled with it).
  if (g_clip && g_clip->quit_seen) {
    const bool kept = !g_clip->quit_file.empty() && std::filesystem::is_regular_file(g_clip->quit_file, ec);
    log.steps.push_back({pre + "quit", g_clip->quit_ok && kept, "clip-quit-wait.png",
                         g_clip->quit_note + "; the program then closed, " +
                             (kept ? path_to_utf8(g_clip->quit_file.filename()) + " kept" : "the clip NOT kept")});
  }
  g_clip.reset();
  ClipJob::pretend_free_space(std::nullopt);
  for (const std::string &s : steps) {
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "its start ended before this step"});
  }
}

}  // namespace

void App::clip_inputs() {
  // long-play's presses from the coin, by the frame the board runs next.
  if (!g_clip || g_clip->phase != opt_.selftest_phase || !g_clip->driving || !machine_ || player_) return;
  const uint64_t f = machine_->frame() + 1, coin = g_clip->coin;
  for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
    const auto button = static_cast<ibara::Button>(b);
    input_.press(button, f >= coin && long_play_held(button, f - coin));
  }
}

void App::clip_after_frame() {
  if (!g_clip || g_clip->phase != opt_.selftest_phase || !machine_) return;
  ClipProbe &g = *g_clip;
  const uint64_t f = machine_->frame();
  if (!player_ && g.recording) {
    if (g.crc.size() <= f) g.crc.resize(f + 1);
    g.crc[f] = {machine_->ram_crc(), machine_->picture_crc()};
  }
  if (practising()) return;  // clip-button-practice's tries: frames of other timelines than those checked
  Pictures &want = player_ ? g.replay : g.live;
  if (const auto it = want.find(f); it != want.end()) upright_picture(machine_->screen(), it->second);
}

void App::add_clip_button_steps() {
  if (opt_.selftest_phase < kClipButtonPhase || opt_.selftest_phase > kClipButtonPinkPhase) return;
  auto g = std::make_shared<ClipProbe>();
  g_clip = g;
  g->phase = opt_.selftest_phase;
  g->ibara = g->phase == kClipButtonPhase;
  const std::string tag = g->ibara ? "" : g->phase == kClipButtonBlkPhase ? "-blk" : "-pink";
  const std::string pre = "clip-button" + tag + "-";
  const uint64_t first_len = g->ibara ? 900 : 180;  // the first clip's frames: 15 seconds (Settings), or 3
  // States every 1000 frames (the program's 3600 would not come in a credit this short), two kept: a 15-second clip
  // (900 frames) always has one before its first frame. The clips, and the board in the background that keeps those
  // states, at the program's normal priority (above): a computer busy with the other groups does not starve them.
  clip_state_every_ = 1000;
  clip_background_ = false;
  shadow_lower_ = false;
  shadow_in_test_ = true;
  seek_in_test_ = true;  // the replay's bar can jump (a clip after a jump)
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  // The board run to frame `at()`: fast-forwarded (eight frames a loop) while far from it, then a frame a loop, and
  // held there (SelfTest::hold_machine) so a press made after this stage is made at that frame exactly. A stage after
  // it lets the board go (`settle`, pad_clip, or once the pause menu is up).
  auto run_to = [this](std::function<uint64_t()> at) {
    return [this, at] {
      // A replay ended before the frame (something went wrong before): on, so the steps say what, rather than the start
      // standing still on the end page.
      if (player_ && replay_done_) {
        if (input_.held(Sys::kFastForward)) push_key(window_, SDL_SCANCODE_INSERT, false);
        st_->fast_frames = 0;
        return true;
      }
      if (!machine_ || mode_ != Mode::kGame) return false;
      const uint64_t target = at(), f = machine_->frame();
      const bool ff = input_.held(Sys::kFastForward);
      if (f + 24 < target) {
        if (!ff) push_key(window_, SDL_SCANCODE_INSERT, true);
        st_->fast_frames = 8;
        return false;
      }
      if (ff) push_key(window_, SDL_SCANCODE_INSERT, false);
      st_->fast_frames = 0;
      if (ff || f < target) return false;
      st_->waiting_for_art = true;
      return true;
    };
  };
  // The board held at a press's frame until the board in the background has kept a state from before `first()` (up to
  // a minute): it runs behind the player's board, the more so while the test fast-forwards, and a clip asked for
  // before it gets there catches up from power-on, which is right but slow. Every clip the test reads back must have
  // come from such a state (check, below), so the states it keeps are checked too.
  auto state_for = [this, g](std::function<uint64_t()> first) {
    return [this, g, first] {
      const uint64_t now = SDL_GetTicksNS();
      if (!g->wait_from) g->wait_from = now;
      const bool done = clip_state_before(first()) || now - g->wait_from > 60'000'000'000ull;
      if (done) g->wait_from = 0;
      return done;
    };
  };
  // After a press: until it shows its note (or a second), then the board let go.
  auto settle = [this, g] {
    return [this, g] {
      if (note_ns_ == g->note_ns && st_->stage_frames < 60) return false;
      st_->waiting_for_art = false;
      return true;
    };
  };
  // The pause menu up (the board stands still under it), then the board let go of.
  auto paused = [this] {
    return [this] {
      if (mode_ != Mode::kMenu || ui_->page() != Page::kPause) return false;
      st_->waiting_for_art = false;
      return true;
    };
  };
  // The pad's clip input (its touchpad): the board held still while the pad is pressed and until the press shows its
  // note, so the frame it was pressed at is the one the stage began at.
  auto pad_clip = [&S_, this, g] {
    S_.push_back([this, g] {
      st_->waiting_for_art = true;  // holds the board (SelfTest::hold_machine)
      g->note_ns = note_ns_;
      g->pressed_at = machine_ ? machine_->frame() : 0;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_TOUCHPAD, true);
      return true;
    });
    S_.push_back([this, g] {
      if (note_ns_ == g->note_ns && st_->stage_frames < 60) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_TOUCHPAD, false);
      st_->waiting_for_art = false;
      return true;
    });
  };
  // The keyboard's clip key, in the same loop's events: the frame is the stage's.
  auto key_clip = [this, g] {
    g->note_ns = note_ns_;
    g->pressed_at = machine_ ? machine_->frame() : 0;
    push_key(window_, SDL_SCANCODE_F9, true);
    push_key(window_, SDL_SCANCODE_F9, false);
  };
  // The screen as it stands, with the note over it when `note` makes one, in English and in Japanese side by side, into
  // OUT/file. The note's words are made in each language by `note`. Returns what is wrong (empty: nothing).
  auto both = [this](const std::string &file, const std::function<std::string()> &note, bool clip_note) {
    std::string wrong;
    const std::string keep = language(), kept_note = note_;
    const uint64_t kept_ns = note_ns_;
    const float kept_for = note_for_;
    const bool kept_clip = note_clip_;
    std::vector<uint8_t> px[2];
    int w = 0, h = 0;
    const char *langs[2] = {"en", "ja"};
    for (int i = 0; i < 2; ++i) {
      set_language(langs[i]);
      if (note) {
        note_ = note();
        note_ns_ = SDL_GetTicksNS() - 600'000'000ull;  // fully shown
        note_for_ = 30.0f;
        note_clip_ = clip_note;
        if (const std::string m = text_.missing_glyphs(note_, Weight::kRegular); !m.empty())
          wrong += (wrong.empty() ? "" : "; ") + std::string("the ") + langs[i] + " note lacks glyphs for " + m;
      }
      render();
      if (note) {
        draw_note(canvas_w_, canvas_h_);
        // In play on this wide canvas the note keeps to the room beside the game, off the playfield.
        const SDL_FRect &p = note_plate_, &game = layout_.footprint;
        if (mode_ == Mode::kGame && p.x < game.x + game.w && p.x + p.w > game.x + 0.5f)
          wrong += (wrong.empty() ? "" : "; ") + std::string("the ") + langs[i] + " note (" +
                   std::to_string(static_cast<int>(p.x)) + " to " + std::to_string(static_cast<int>(p.x + p.w)) +
                   ") covers the game (from " + std::to_string(static_cast<int>(game.x)) + ")";
        // And off the gadgets beside it (drawn on this same canvas).
        if (mode_ == Mode::kGame)
          for (const SDL_FRect &b : gadgets_.last_plan().boxes())
            if (b.w > 0 && b.h > 0 && p.x < b.x + b.w && p.x + p.w > b.x && p.y < b.y + b.h && p.y + p.h > b.y) {
              wrong += (wrong.empty() ? "" : "; ") + std::string("the ") + langs[i] + " note (rows " +
                       std::to_string(static_cast<int>(p.y)) + " to " + std::to_string(static_cast<int>(p.y + p.h)) +
                       ") covers a gadget (rows " + std::to_string(static_cast<int>(b.y)) + " to " +
                       std::to_string(static_cast<int>(b.y + b.h)) + ")";
              break;
            }
      }
      int pw = 0, ph = 0;
      if (!read_canvas(px[i], pw, ph) || (i && (pw != w || ph != h))) wrong += (wrong.empty() ? "" : "; ") + std::string("no picture");
      w = pw;
      h = ph;
      present();
    }
    set_language(keep);
    note_ = kept_note;
    note_ns_ = kept_ns;
    note_for_ = kept_for;
    note_clip_ = kept_clip;
    if (px[0].empty() || px[1].empty()) return wrong.empty() ? std::string("no picture") : wrong;
    std::vector<uint8_t> out(static_cast<size_t>(w) * 2 * h * 3);
    for (int y = 0; y < h; ++y) {
      std::copy_n(&px[0][static_cast<size_t>(y) * w * 3], static_cast<size_t>(w) * 3, &out[static_cast<size_t>(y) * w * 6]);
      std::copy_n(&px[1][static_cast<size_t>(y) * w * 3], static_cast<size_t>(w) * 3,
                  &out[static_cast<size_t>(y) * w * 6 + static_cast<size_t>(w) * 3]);
    }
    if (!write_png(st_->out / file, out, w * 2, h)) wrong += (wrong.empty() ? "" : "; ") + std::string("the picture could not be written");
    return wrong;
  };
  auto art_ready = [this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };

  S_.push_back(art_ready);
  S_.push_back(wait(20));

  // clip-button-settings (Ibara): the length and the size on the Game page, by the menus' keys.
  if (g->ibara) {
    S_.push_back([this] {
      ui_->open(Page::kTitle);
      ui_->push(Page::kSettings);
      ui_->set_tab(3);
      ui_->set_selection(Page::kSettings, 4);  // Clip length (after Operator menu, CPU timing, Run-ahead, Ghost)
      return true;
    });
    S_.push_back(wait(20));
    S_.push_back(key(SDL_SCANCODE_LEFT));  // 30 s to 15 s
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_DOWN));  // Clip size
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_LEFT));  // Best, round to 10 MB
    S_.push_back(wait(40));
    S_.push_back([=, this] {
      std::string warning;
      const Settings back = load_settings(opt_.data, warning);
      std::ifstream in(settings_path(opt_.data), std::ios::binary);
      std::stringstream text;
      text << in.rdbuf();
      const bool keys = text.str().find("clip_keys = [\"F9\"]") != std::string::npos &&
                        text.str().find("clip_pad = [\"touchpad\"]") != std::string::npos;
      const std::string length = ui_->row_value(S::kClipLength), size = ui_->row_value(S::kClipSize);
      std::string wrong = both("clip-settings.png", nullptr, false);
      // The size's notes (a no-break space keeps a number with its unit) drawn with glyphs each language's face has.
      const std::string keep = language();
      for (const char *lang : {"en", "ja"}) {
        set_language(lang);
        const std::string notes = format(tr(S::kClipSizeAbout), {"9", "15"}) + format(tr(S::kClipSizeNoFit), {"60", "10"});
        if (const std::string m = text_.missing_glyphs(notes, Weight::kRegular); !m.empty())
          wrong += (wrong.empty() ? "" : "; ") + std::string("the ") + lang + " size note lacks glyphs for " + m;
      }
      set_language(keep);
      // 60 seconds do not fit in 10 MB: the size's note says so.
      settings_.clip_seconds = 60;
      wrong += both("clip-settings-no-fit.png", nullptr, false);
      settings_.clip_seconds = 15;
      const bool ok = settings_.clip_seconds == 15 && settings_.clip_size == 2 && back.clip_seconds == 15 &&
                      back.clip_size == 2 && length == "15 s" && size == "10 MB" && keys && wrong.empty() &&
                      ui_->page() == Page::kSettings && ui_->tab() == 3;
      step(pre + "settings", ok, "clip-settings.png",
           "Settings > Game, Left on Clip length and on Clip size: shown as \"" + length + "\" and \"" + size +
               "\", read back from settings.toml as " + std::to_string(back.clip_seconds) + " seconds and size " +
               std::to_string(back.clip_size) + " (10 MB)" + (keys ? ", the clip's own binding written (F9, touchpad)" : ", the clip's binding NOT written") +
               "; English beside Japanese, and 60 seconds at 10 MB in clip-settings-no-fit.png" +
               (wrong.empty() ? "" : "; " + wrong));
      return true;
    });
  } else {
    S_.push_back([this] {
      settings_.clip_seconds = static_cast<int>(kShortSeconds);
      return true;
    });
  }

  // Play, then the credit's plan.
  S_.push_back([this] {
    ui_->open(Page::kTitle);
    return true;
  });
  S_.push_back(wait(10));
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  S_.push_back([this] {
    if (ui_->page() != Page::kTitle) return false;
    ui_->set_selection(Page::kTitle, 0);  // Play
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back([this, g, first_len] {
    if (mode_ != Mode::kGame || !machine_) return false;
    g->coin = machine_->frame() + 40;
    g->driving = true;
    g->pause_at = g->coin + 900;
    g->clip_at = g->coin + (g->ibara ? 1500 : 1000);
    g->end = g->clip_at + (g->ibara ? 400 : 200);
    g->mark_in = g->coin + 700;
    g->mark_out = g->mark_in + 180;
    g->replay_clip_at = g->coin + (g->ibara ? 1300 : 900);
    // The pictures each clip's first and last frames must show, and their neighbours'.
    auto keep = [](Pictures &p, uint64_t f) {
      for (int o = -kNear; o <= kNear; ++o) p[f + o];
    };
    keep(g->live, g->clip_at - first_len + 1);
    keep(g->live, g->clip_at);
    if (g->ibara) {
      keep(g->live, g->clip_at + 20 - 179);  // the first waiting: 3 seconds to the second press
      keep(g->live, g->clip_at + 20);
      keep(g->replay, g->mark_in);
      keep(g->replay, g->mark_out);
    }
    keep(g->replay, g->replay_clip_at - 179);
    keep(g->replay, g->replay_clip_at);
    return true;
  });

  if (g->ibara) {
    // clip-button-failure: paused, the disk pretended full.
    S_.push_back(run_to([g] { return g->pause_at; }));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(paused());
    S_.push_back(wait(20));
    S_.push_back([this, g, key_clip] {
      if (ui_->page() != Page::kPause) return false;
      ClipJob::pretend_free_space(uint64_t{1} << 20);
      g->outcomes_before = clip_outcomes_.size();
      key_clip();
      return true;
    });
    S_.push_back([this, g] {
      const uint64_t now = SDL_GetTicksNS();
      if (!g->wait_from) g->wait_from = now;
      const bool done = clip_outcomes_.size() > g->outcomes_before || now - g->wait_from > 60'000'000'000ull;
      if (done) g->wait_from = 0;  // the clock is the last wait's again
      return done;
    });
    S_.push_back([=, this] {
      ClipJob::pretend_free_space(std::nullopt);
      const bool made = clip_outcomes_.size() > g->outcomes_before;
      const ClipOutcome o = made ? clip_outcomes_.back() : ClipOutcome{};
      // The engine's own sentence, as the job reports the room it needed and the 1 MB pretended free.
      const uint64_t needed_mb = (clip_job_.space_needed() + (1u << 20) - 1) >> 20;
      g->needed_mb = needed_mb;
      auto sentence = [needed_mb] {
        return format(tr(S::kClipNotSaved), {format(tr(S::kClipDiskFull), {std::to_string(needed_mb), "1"})});
      };
      const std::string want = sentence();
      const bool paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
      const std::string wrong = both("clip-note-failed.png", sentence, false);
      const bool ok = made && !o.ok && clip_job_.disk_full() && o.note == want && note_ == want && paused &&
                      o.file.empty() && wrong.empty();
      step(pre + "failure", ok, "clip-note-failed.png",
           std::string(made ? "the clip ended" : "NO clip ended") + (o.ok ? " made (it should have failed)" : " not made") +
               ", the note over the pause menu: \"" + o.note + "\"" + (o.note == want ? "" : " (wanted \"" + want + "\")") +
               "; the log's: " + o.detail + "; English beside Japanese" + (wrong.empty() ? "" : "; " + wrong));
      return true;
    });
    // clip-button-folder: the pause menu's entry.
    S_.push_back([this] {
      ui_->set_selection(Page::kPause, 6);  // Screenshots and clips
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      const std::filesystem::path dir = game_dir(opt_.data, game_id());
      std::error_code ec;
      const bool dirs = std::filesystem::is_directory(dir / "screenshots", ec) &&
                        std::filesystem::is_directory(clips_dir(opt_.data, game_id()), ec);
      const std::string wrong = both("clip-pause.png", nullptr, false);
      const bool ok = media_opened_ == dir && dirs && ui_->page() == Page::kPause && wrong.empty();
      step(pre + "folder", ok, "clip-pause.png",
           "the pause menu's Screenshots and clips opened " + path_to_utf8(media_opened_) +
               (media_opened_ == dir ? " (the game's folder)" : " (NOT the game's folder " + path_to_utf8(dir) + ")") +
               (dirs ? ", with screenshots/ and clips/ in it" : ", WITHOUT screenshots/ and clips/") +
               " (the system's file manager is not opened under the self-test); English beside Japanese" +
               (wrong.empty() ? "" : "; " + wrong));
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // back to play
    S_.push_back(wait(5));
  }

  // The clip in play, with the keyboard's key.
  S_.push_back(run_to([g] { return g->clip_at; }));
  S_.push_back(state_for([g, first_len] { return g->clip_at - first_len + 1; }));
  S_.push_back([this, g, key_clip] {
    g->outcomes_before = clip_outcomes_.size();
    key_clip();
    return true;
  });
  S_.push_back(settle());
  S_.push_back([=, this] {
    const std::string seconds = g->ibara ? "15" : std::to_string(kShortSeconds);
    auto saying = [seconds] { return format(tr(S::kClipSaving), {seconds}); };
    const bool asked = note_ns_ != g->note_ns && note_ == saying() && note_clip_;
    const bool frames = clip_running_.last == g->clip_at && clip_running_.first == g->clip_at - first_len + 1;
    const std::string wrong = both("clip-note-saving" + tag + ".png", saying, true);
    g->play_ok = asked && frames && wrong.empty();
    g->play_note = "the key at frame " + std::to_string(g->pressed_at) + " in play: \"" + note_ + "\"" +
                   (asked ? "" : " (NOT the clip's note)") +
                   (frames ? "" : "; the clip asked for frames " + std::to_string(clip_running_.first) + " to " +
                                      std::to_string(clip_running_.last) + ", not those planned") +
                   " (clip-note-saving" + tag + ".png)" + (wrong.empty() ? "" : "; " + wrong);
    if (g->ibara) settings_.clip_seconds = static_cast<int>(kShortSeconds);  // the clips after it are short
    if (g->ibara) {
      // clip-button-failure's sentence, the longest note, as it would stand in play: beside the game, over lines.
      const uint64_t mb = g->needed_mb;
      const std::string bad = both("clip-note-failed-play.png", [mb] {
        return format(tr(S::kClipNotSaved), {format(tr(S::kClipDiskFull), {std::to_string(mb), "1"})});
      }, false);
      for (auto &s : st_->log->steps)
        if (s.name == pre + "failure") {
          s.ok = s.ok && bad.empty();
          s.note += "; in play beside the game, clip-note-failed-play.png" + (bad.empty() ? "" : ": " + bad);
        }
    }
    return true;
  });

  if (g->ibara) {
    // clip-button-queue: three presses wait, a fourth is refused.
    S_.push_back(run_to([g] { return g->clip_at + 20; }));
    pad_clip();
    S_.push_back([this, g] {
      g->queue_ok = clip_queue_.size() == 1 && note_ == format(tr(S::kClipQueued), {"1"}) &&
                    clip_queue_.front().last == g->clip_at + 20;
      g->queue_note = "while the first was made, the pad's touchpad at " + std::to_string(g->pressed_at) + ": \"" +
                      note_ + "\"";
      return true;
    });
    S_.push_back(run_to([g] { return g->clip_at + 40; }));
    S_.push_back([key_clip] {
      key_clip();
      return true;
    });
    S_.push_back(settle());
    S_.push_back(run_to([g] { return g->clip_at + 60; }));
    pad_clip();
    S_.push_back([this, g] {
      g->queue_ok = g->queue_ok && clip_queue_.size() == 3 && note_ == format(tr(S::kClipQueued), {"3"});
      g->queue_note += ", the key, then the pad again: \"" + note_ + "\" with " + std::to_string(clip_queue_.size()) +
                       " waiting";
      return true;
    });
    S_.push_back(run_to([g] { return g->clip_at + 80; }));
    S_.push_back([key_clip] {
      key_clip();
      return true;
    });
    S_.push_back(settle());
    S_.push_back([=, this] {
      const bool full = clip_queue_.size() == 3 && note_ == tr(S::kClipFull);
      g->queue_note += "; a fifth press: \"" + note_ + "\", " + std::to_string(clip_queue_.size()) +
                       " still waiting (clip-note-full.png); the second and third waiting dropped by the test";
      const std::string wrong = both("clip-note-full.png", [] { return std::string(tr(S::kClipFull)); }, false);
      g->queue_ok = g->queue_ok && full && wrong.empty();
      if (!wrong.empty()) g->queue_note += " (" + wrong + ")";
      // The second and third waiting are dropped: the group would take a minute more to make them.
      clip_queue_.resize(1);
      return true;
    });
  }

  // The credit's end: its frames against the reference board's, then out to the title menu (the replay is kept).
  S_.push_back(run_to([g] { return g->end; }));
  S_.push_back([this, g] {
    g->recording = false;
    g->driving = false;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) input_.press(static_cast<ibara::Button>(b), false);
    // The board in the background over the credit (Quit to menu powers on another).
    g->shadow_lost = clip_shadow_.lost() || !clip_shadow_.running();
    g->shadow_made = clip_shadow_.made();
    g->shadow_at = clip_shadow_.frame();
    g->shadow_save_ms = clip_shadow_.save_ms();
    g->feed_ms = clip_feed_ms_;
    g->feed_state_ms = clip_feed_state_ms_;
    g->feed_mean_ms = clip_feed_frames_ ? clip_feed_total_ms_ / static_cast<double>(clip_feed_frames_) : 1e9;
    g->start_ms = shadow_start_ms_;
    ibara::Roms roms = clip_roms_ ? *clip_roms_ : machine_->roms();
    Replay head = rec_;
    head.inputs.clear();
    g->reference = std::async(std::launch::async, reference_frames, std::move(roms), std::move(head), g->coin, g->end);
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(paused());
  S_.push_back(wait(10));
  S_.push_back([this] {
    if (ui_->page() != Page::kPause) return false;
    ui_->set_selection(Page::kPause, ui_->entries(Page::kPause) - 1);  // Quit to menu
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back([this] { return mode_ == Mode::kMenu && ui_->page() == Page::kTitle && !last_replay_.empty(); });
  // clip-button-same.
  S_.push_back([this, g] { return g->reference.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
  S_.push_back([=, this] {
    const std::vector<std::array<uint32_t, 2>> ref = g->reference.get();
    uint64_t compared = 0, differ = 0, first_differ = 0;
    for (uint64_t f = 1; f <= g->end && f < ref.size(); ++f) {
      if (f >= g->crc.size()) break;
      ++compared;
      if (g->crc[f] != ref[f]) {
        ++differ;
        if (!first_differ) first_differ = f;
      }
    }
    // The loop's part of the clips' states: a frame's buttons handed over (and a picture CRC once in 1000 frames), a few
    // microseconds on the mean; the states themselves (Machine::save_state, 50 to 90 ms) on the other board's thread.
    // A state taken on the loop (50 to 90 ms) would land on the frames a state is kept at: their longest is held to half
    // a frame. The longest of all the frames, and the board's start, are reported, not held: on a computer busy with
    // every other group the system takes the loop's thread away mid-measure at any frame (12 ms was seen once in a
    // credit, the mean staying at 26 us), and the mean, held, shows a loop that does more than it should each frame.
    constexpr double kMostMeanMs = 0.2, kMostOnceMs = 8.0;
    const bool ok = compared == g->end && differ == 0 && !g->shadow_lost && g->shadow_made >= 2 &&
                    g->feed_mean_ms <= kMostMeanMs && g->feed_state_ms <= kMostOnceMs;
    step(pre + "same", ok, "",
         std::to_string(compared) + " frames of the credit (power-on to frame " + std::to_string(g->end) + ", the coin at " +
             std::to_string(g->coin) + ", clips asked for at " + std::to_string(g->clip_at) +
             (g->ibara ? " and after, one paused at " + std::to_string(g->pause_at) : "") +
             ") held against a board that played the same presses with no clip: " +
             (differ ? std::to_string(differ) + " differ in RAM or picture CRC, the first at frame " + std::to_string(first_differ)
                     : std::string("every RAM and picture CRC the same")) +
             "; the board in the background " + (g->shadow_lost ? "FELL OUT OF STEP or stopped" : "kept step") + ", at frame " +
             std::to_string(g->shadow_at) + " with " + std::to_string(g->shadow_made) + " states kept (at least 2), each " +
             "taking its own thread up to " + fixed(g->shadow_save_ms, 1) + " ms; handing it a frame took the loop " +
             fixed(g->feed_mean_ms * 1000.0, 1) + " us on the mean (at most " + fixed(kMostMeanMs * 1000.0, 0) +
             "), " + fixed(g->feed_state_ms, 2) + " ms at most at a frame a state is kept at (at most " +
             fixed(kMostOnceMs, 0) + "), " + fixed(g->feed_ms, 2) + " ms at most at any frame, its start " +
             fixed(g->start_ms, 2) + " ms");
    return true;
  });

  // The replay: from the Replays page's action, the newest.
  S_.push_back([this] {
    refresh_replays();
    if (replays_.empty()) return false;
    ui_->push(Page::kReplays);
    ui_->action_index = 0;
    ui_->actions.push_back(Action::kWatchReplay);
    return true;
  });
  S_.push_back([this] { return player_.has_value() && mode_ == Mode::kGame; });

  if (g->ibara) {
    // clip-button-marks: the stretch's start and end from the replay's pause menu, then saved.
    S_.push_back(run_to([g] { return g->mark_in; }));
    S_.push_back(state_for([g] { return g->mark_in; }));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(paused());
    S_.push_back(wait(15));
    S_.push_back([this] {
      if (ui_->page() != Page::kPause) return false;
      ui_->set_selection(Page::kPause, 3);  // Mark clip start (after Resume, Practice from here, Restart replay)
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back(wait(4));
    S_.push_back([this, g] {
      g->marks_ok = mark_in_ == static_cast<int64_t>(g->mark_in) && mode_ == Mode::kGame &&
                    note_ == format(tr(S::kClipMarkedStart), {shown_length(g->mark_in / 60.024)});
      g->marks_note = "Mark clip start at frame " + std::to_string(mark_in_) + ": \"" + note_ + "\", " +
                      (mode_ == Mode::kGame ? "the replay went on" : "the replay did NOT go on");
      return true;
    });
    S_.push_back(run_to([g] { return g->mark_out; }));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(paused());
    S_.push_back(wait(15));
    S_.push_back([this] {
      if (ui_->page() != Page::kPause) return false;
      ui_->set_selection(Page::kPause, 3);  // Mark clip end
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      auto marked = [out = g->mark_out] { return format(tr(S::kClipMarkedEnd), {shown_length(out / 60.024), "3"}); };
      const std::string want = marked();
      // Resume, Practice from here, Restart replay, Save marked clip, Clear clip marks, Settings, Controls,
      // Screenshots and clips, Stop.
      const bool on = mark_out_ == static_cast<int64_t>(g->mark_out) && mode_ == Mode::kMenu &&
                      ui_->page() == Page::kPause && note_ == want && ui_->entries(Page::kPause) == 9;
      const std::string wrong = both("clip-replay-marks.png", marked, false);
      g->marks_ok = g->marks_ok && on && wrong.empty();
      g->marks_note += "; Mark clip end at " + std::to_string(mark_out_) + ": \"" + note_ + "\", the menu then with " +
                       std::to_string(ui_->entries(Page::kPause)) + " entries (clip-replay-marks.png)" +
                       (wrong.empty() ? "" : "; " + wrong);
      // Save marked clip (the same entry).
      g->note_ns = note_ns_;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back(wait(4));
    S_.push_back([this, g] {
      const bool asked = note_ns_ != g->note_ns && mark_in_ < 0 && mark_out_ < 0;
      g->marks_ok = g->marks_ok && asked;
      g->marks_note += "; Save marked clip: \"" + note_ + "\"" + (asked ? ", the marks cleared" : ", NOT asked for");
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(4));
  }

  // A jump back on the replay's bar first, past the clip's start to before it: the board in the background starts
  // again from the place jumped to (a frame out of order would stop it for the rest of the replay), the clip after it
  // comes from a state of its own.
  S_.push_back(run_to([g] { return g->replay_clip_at - 100; }));
  // The board held there until the replay's seek has played past the place (up to two minutes by the clock): the test
  // fast-forwards faster than a busy computer's seek may go, and a jump asked for before it is there waits while the
  // replay plays on, to its end.
  S_.push_back([this, g] {
    g->jump_to = g->replay_clip_at - 500;
    if (!g->wait_from) g->wait_from = SDL_GetTicksNS();
    const bool there = replay_seek_ && (replay_seek_->done() || replay_seek_->reached() > g->jump_to);
    if (!there && replay_seek_ && replay_seek_->problem().empty() &&
        SDL_GetTicksNS() - g->wait_from < 120'000'000'000ull)
      return false;
    g->jumps_before = bar_.jumps;
    g->wait_from = SDL_GetTicksNS();
    st_->waiting_for_art = false;
    bar_go(g->jump_to, true);
    return true;
  });
  S_.push_back([this, g] {
    if (bar_.jumps > g->jumps_before || replay_done_ || SDL_GetTicksNS() - g->wait_from > 30'000'000'000ull) {
      g->wait_from = 0;
      return true;
    }
    return false;
  });
  S_.push_back([this, g] {
    const bool jumped = bar_.jumps > g->jumps_before && bar_.last_frame == g->jump_to;
    const bool from = shadow_from_ && shadow_from_frame_ == g->jump_to;
    g->replay_note = "a jump back on the bar from " + std::to_string(g->replay_clip_at - 100) + " to " +
                     std::to_string(g->jump_to) + (jumped ? "" : " NOT made") +
                     (from ? ", the board in the background to start again from there"
                           : ", the board in the background NOT started again from there");
    g->replay_ok = jumped && from;
    return true;
  });
  // The clip in the replay, with the pad.
  S_.push_back(run_to([g] { return g->replay_clip_at; }));
  S_.push_back(state_for([g] { return g->replay_clip_at - 179; }));
  pad_clip();
  S_.push_back([this, g] {
    const bool step = clip_shadow_.running() && !clip_shadow_.lost() && clip_shadow_.frame() > g->jump_to;
    g->replay_ok = g->replay_ok && step && note_ns_ != g->note_ns && player_.has_value() &&
                   g->pressed_at == g->replay_clip_at;
    g->replay_note += std::string(step ? ", and it kept step (at " : ", and it did NOT keep step (at ") +
                      std::to_string(clip_shadow_.frame()) + (clip_shadow_.lost() ? ", lost)" : ")") +
                      "; in the replay at frame " + std::to_string(g->pressed_at) + ", the pad's touchpad: \"" + note_ +
                      "\"";
    return true;
  });

  // clip-button-practice (Ibara): the replay taken over where it is, then Start again. Each is another timeline than
  // the one before: the states kept of the replay (and of the first try) go, and the board in the background starts
  // from the practice's start; no state from before it is handed to a clip. Then on, so the quit's clip (below) is of
  // the second try alone, from its start's state.
  if (g->ibara) {
    S_.push_back([this] {
      if (player_ && replay_done_) return true;  // ended early: the step says it is not practising
      if (!player_ || mode_ != Mode::kGame) return false;
      ui_->actions.push_back(Action::kPracticeTakeOverHere);
      return true;
    });
    S_.push_back(wait(2));
    auto practice_ok = [this](std::string &said) {
      const PracticeCredit *c = practising() && practice_ && practice_->credit ? practice_->credit.get() : nullptr;
      const bool on = c && !player_;
      const uint64_t start = c ? c->start_frame : 0;
      const bool from = on && shadow_from_ && shadow_from_frame_ == start;
      const bool none_before = on && !clip_state_before(start);
      said = std::string(on ? "practising" : "NOT practising") + " from frame " + std::to_string(start) +
             (from ? ", the board in the background from its start" : ", the board in the background NOT from its start") +
             (none_before ? ", no state from before it handed out" : ", a state from BEFORE it still handed out");
      return on && from && none_before;
    };
    S_.push_back([g, practice_ok] {
      std::string said;
      g->practice_ok = practice_ok(said);
      g->practice_note = "Practice from here in the replay: " + said;
      return true;
    });
    S_.push_back(wait(120));
    S_.push_back([this] {
      if (practising()) ui_->actions.push_back(Action::kPracticeAgain);
      return true;
    });
    S_.push_back(wait(2));
    S_.push_back([this, g, practice_ok] {
      std::string said;
      const bool ok = practice_ok(said);
      const int tries = practising() && practice_ ? practice_->tries : 0;
      g->practice_ok = g->practice_ok && ok && tries == 2;
      g->practice_note += "; 120 frames on, Start again (try " + std::to_string(tries) + "): " + said;
      return true;
    });
    // On past the quit clip's 3 seconds.
    S_.push_back(wait(240));
    S_.push_back([=, this] {
      const uint64_t f = machine_ ? machine_->frame() : 0;
      const bool from = f > 179 && clip_state_before(f - 179) != nullptr;
      g->practice_ok = g->practice_ok && from;
      g->practice_note += std::string("; 240 frames on, a clip there ") +
                          (from ? "starts from the second try's start" : "has NO state to start from");
      step(pre + "practice", g->practice_ok, "", g->practice_note);
      return true;
    });
  }

  // Every clip made (or failed), then checked.
  S_.push_back([this, g] {
    // Up to three minutes by the clock (a loop's length changes with what is on the screen).
    const uint64_t now = SDL_GetTicksNS();
    if (!g->wait_from) g->wait_from = now;
    const size_t want = g->ibara ? 5 : 2;
    return (clip_outcomes_.size() >= want && clip_queue_.empty() && !clip_prep_.valid() && !clip_job_.running()) ||
           now - g->wait_from > 180'000'000'000ull;
  });
  S_.push_back([=, this] {
    auto find = [&](uint64_t first, uint64_t last) -> const ClipOutcome * {
      for (const ClipOutcome &o : clip_outcomes_)
        if (o.first == first && o.last == last) return &o;
      return nullptr;
    };
    auto check = [&](const std::string &name, uint64_t first, uint64_t last, const Pictures &board, uint64_t max_bytes,
                     const std::string &extra, bool also, const std::string &shot) {
      const ClipOutcome *o = find(first, last);
      std::string note, wrong;
      if (!o) {
        wrong = "no clip of frames " + std::to_string(first) + " to " + std::to_string(last) + " was made (made:";
        for (const ClipOutcome &c : clip_outcomes_)
          wrong += " " + std::to_string(c.first) + "-" + std::to_string(c.last) + (c.ok ? "" : " failed: " + c.detail);
        wrong += clip_queue_.empty() ? ")" : "; " + std::to_string(clip_queue_.size()) + " still waiting)";
      }
      else if (!o->ok)
        wrong = "the clip failed: " + o->detail;
      else
        wrong = verify_clip(o->file, first, last, board, max_bytes, note);
      // From a state the board in the background kept (the test waited for one before each press).
      if (o && o->ok && !o->from_state)
        wrong += (wrong.empty() ? "" : "; ") + std::string("it caught up from power-on, NOT from a state kept");
      const bool said = o && o->ok && o->note == format(tr(S::kClipDone), {path_to_utf8(o->file.filename())});
      if (o && o->ok && !said) wrong += (wrong.empty() ? "" : "; ") + std::string("the note said \"") + o->note + "\"";
      step(name, wrong.empty() && also, shot,
           (o ? std::string(o->from_state ? "from a state kept, " : "from power-on, ") + "made in " + fixed(o->seconds, 1) +
                    " s, \"" + o->note + "\"; " : std::string()) +
               note + (wrong.empty() ? "" : "; " + wrong) + (extra.empty() ? "" : "; " + extra));
      return o;
    };
    const ClipOutcome *played = check(pre + "play", g->clip_at - first_len + 1, g->clip_at, g->live,
                                      g->ibara ? Settings::kClipSizes[2] : 0, g->play_note, g->play_ok, "");
    if (played && played->ok) {
      // The second note, pictured: the file's name in each language.
      const std::string name = path_to_utf8(played->file.filename());
      const std::string file = "clip-note-saved" + tag + ".png";
      const std::string wrong = both(file, [name] { return format(tr(S::kClipDone), {name}); }, false);
      auto &s = st_->log->steps.back();
      s.shot = file;
      if (!wrong.empty()) {
        s.ok = false;
        s.note += "; " + wrong;
      }
    }
    if (g->ibara) {
      check(pre + "queue", g->clip_at + 20 - 179, g->clip_at + 20, g->live, 0, g->queue_note, g->queue_ok,
            "clip-note-full.png");
      check(pre + "marks", g->mark_in, g->mark_out, g->replay, 0, g->marks_note, g->marks_ok, "clip-replay-marks.png");
    }
    check(pre + "replay", g->replay_clip_at - 179, g->replay_clip_at, g->replay, 0, g->replay_note, g->replay_ok, "");
    if (!g->ibara) quit_ = true;
    return true;
  });
  if (!g->ibara) return;

  // clip-button-quit: one more clip asked for, then the window closed as the player closes it.
  S_.push_back([this, g] {
    clip_quit_test_ = true;
    g->quit_seen = true;
    g->outcomes_before = clip_outcomes_.size();
    clip_button();
    SDL_Event e{};
    e.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    e.window.windowID = SDL_GetWindowID(window_);
    SDL_PushEvent(&e);
    g->wait_from = SDL_GetTicksNS();
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([=, this] {
    const std::string want = format(tr(S::kClipQuitWait), {"1"});
    const bool held = clip_quit_wait_ && !quit_ && clips_to_go() == 1 && note_ == want && note_clip_;
    const std::string wrong = both("clip-quit-wait.png", [] { return format(tr(S::kClipQuitWait), {"1"}); }, true);
    g->quit_ok = held && wrong.empty();
    g->quit_note = std::string("the window closed while a clip was made: ") +
                   (held ? "the program stayed open, the note \"" + note_ + "\""
                         : "NOT held (waiting " + std::string(clip_quit_wait_ ? "yes" : "no") + ", " +
                               std::to_string(clips_to_go()) + " to go, the note \"" + note_ + "\")") +
                   (wrong.empty() ? "" : "; " + wrong);
    return true;
  });
  // The clip said: the loop after this one closes the program (collect_clips). Three minutes at most by the clock.
  S_.push_back([this, g] {
    const bool timed_out = SDL_GetTicksNS() - g->wait_from > 180'000'000'000ull;
    if (clip_outcomes_.size() <= g->outcomes_before && !timed_out) return false;
    const bool said = clip_outcomes_.size() > g->outcomes_before;
    const ClipOutcome *o = said ? &clip_outcomes_.back() : nullptr;
    const bool saved = o && o->ok;
    g->quit_ok = g->quit_ok && saved && !quit_ && clip_quit_wait_;
    if (saved) g->quit_file = o->file;
    g->quit_note += saved ? "; the clip saved, \"" + o->note + "\", made in " + fixed(o->seconds, 1) + " s"
                    : o   ? "; the clip NOT saved: " + o->detail
                          : "; no clip said in three minutes";
    if (timed_out) quit_ = true;  // asked again: the program closes now
    return true;
  });
}

// Its groups and its start's steps, registered for run_selftest (selftest_groups.h).
namespace {
struct ClipButtonSteps;
}  // namespace

template <>
void App::group_steps<ClipButtonSteps>() {
  add_clip_button_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kClipButtonPhase && p <= kClipButtonPinkPhase; }, &App::group_steps<ClipButtonSteps>);
[[maybe_unused]] const bool kClipButtonGroup = selftest_group("clip-button", 420, [](SelftestRun &r) {
  clip_button_selftests(r.log, r.options, r.art, kClipButtonPhase);
});
[[maybe_unused]] const bool kClipButtonBlkGroup = selftest_group("clip-button-blk", 430, [](SelftestRun &r) {
  clip_button_selftests(r.log, r.options, r.art, kClipButtonBlkPhase);
});
[[maybe_unused]] const bool kClipButtonPinkGroup = selftest_group("clip-button-pink", 440, [](SelftestRun &r) {
  clip_button_selftests(r.log, r.options, r.art, kClipButtonPinkPhase);
});

}  // namespace

}  // namespace rg
