// The replay's bar (app_replay_bar.cpp, ui_replay_bar.cpp) and the replays page's start at a mark: one group a game,
// so they run side by side: `replay-screen` (Ibara, the self-test's set), `replay-screen-blk` (Black Label) and
// `replay-screen-pink` (Pink Sweets); the last two look for their zips in ROSEGARDEN_SELFTEST_ROMS and report their
// steps skipped when the set is not there. Each step's name carries its group's tail (-blk, -pink).
//
// Before the start, a credit is recorded on a board of the group's own, from power-on (factory-fresh EEPROM, the
// self-test's clock) with the achievements' presses from the scenarios' coin, continued after a game over, to ten seconds
// after the first boss or mid-boss comes (or a give-up), and kept as the program keeps one in the start's replays
// folder: the straight playback, each frame's work RAM and picture CRCs, and the moments a MomentWatch finds in it.
// Then the program is started and watches it from its Replays page:
//
//   replay-screen-wait    a place far past where the seek's worker has got to, clicked on the bar: the bar says it is
//                         not reached yet (its words drawn), the replay plays on meanwhile, and once the worker passes it
//                         the board is there, the straight playback's frame.
//   replay-screen-keys    Right goes on five seconds (301 frames) from where the replay stood, Left back as far; Right
//                         held goes further, by steps of five seconds at least four times over; Page Up and Page Down
//                         go to the mark before and after, the bar naming it ("Stage 1 boss"). Each jump's board is the
//                         straight playback's at the place asked for, and the picture shown is made from it.
//   replay-screen-pad     the same with the pad: the d-pad right, the shoulder buttons from mark to mark.
//   replay-screen-mouse   the mouse over the track shows where it points (the hairline's place); pressed on the track
//                         and dragged, the board goes to the place under the pointer where it was let go.
//   replay-screen-speed   frame advance stops the board and steps one frame a press, a jump while stepping lands on its
//                         place and stays still, slow motion runs half the frames, and under the pause menu the board
//                         and the bar stand still (Right there moves the menu, not the replay).
//   replay-screen-bar     pictures of the bar wide (1920 x 1080), upright (1080 x 1920) and on a handheld (1280 x 800,
//                         the pad's A the last press: capitals at least 12 px, LB RB named for the marks, no key of the
//                         keyboard): its times, legend and keys drawn inside it and clear of each other; its marks are those of the straight playback once the
//                         worker is done; upright it lies in the band below the picture, over none of it; and after a
//                         few seconds untouched it is away, wide and upright (within 4 s of its own clock, which counts
//                         the self-test's loops: a starved PC's loops come slowly): every pixel of the board's picture on
//                         the screen is as the picture alone draws it.
//   replay-screen-start   the Replays page shows the replay's stage and score; before the replay has played to its end it
//                         offers its beginning only and says when it will offer more; once its seek is done (the moments
//                         file written beside it) its marks are offered, one chosen with Right, and Enter starts the
//                         replay there: the straight playback's frame.
//   replay-screen-frames  every frame shown while the replay played, before and after each jump, is the straight
//                         playback's (work RAM and picture).
//   replay-screen-marks   the replay is watched with Enemy bullets on (Outline): after each jump the first picture of the
//                         new place marks no bullet, the bullets read at the place left being forgotten as a state's load
//                         forgets them; and at least one jump left a place where bullets were marked.
#include <algorithm>
#include <cmath>
#include <set>

#include "app.h"
#include "hud.h"
#include "ink_log.h"
#include "machine_engine.h"
#include "replay_marks_of.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

// The museum's 80..83, the rank screen's 84..86, the bullets screen's 87, the paths' and the log's 90..92, the practice
// screen's 93..95.
constexpr int kReplayScreenPhase = 96, kReplayScreenBlkPhase = 97, kReplayScreenPinkPhase = 98;
constexpr uint64_t kCoinAt = 1500;        // the scenarios' coin
constexpr uint64_t kGiveUp = 9000;        // frames after it
constexpr uint64_t kAfterBoss = 600;      // frames recorded after the first boss or mid-boss comes
constexpr uint64_t kOutBeforeCoin = 150;  // frames player 1 is out before a continue is bought
constexpr double kJumpWait = 90;          // seconds a jump may wait for the worker
constexpr double kDoneWait = 150;         // seconds the worker may take to play the whole credit
const char *const kSteps[] = {"replay-screen-wait", "replay-screen-keys",  "replay-screen-pad",   "replay-screen-mouse",
                              "replay-screen-speed", "replay-screen-bar", "replay-screen-start", "replay-screen-frames",
                              "replay-screen-marks"};

double seconds_since(uint64_t ns) { return static_cast<double>(SDL_GetTicksNS() - ns) / 1e9; }

struct Probe {
  int phase = 0;
  const GameDesc *game = nullptr;
  std::string tail;  // "", "-blk", "-pink"
  std::filesystem::path replay;
  uint64_t frames = 0;
  std::vector<uint32_t> ram, picture;  // the straight playback, by frame (0: power-on)
  std::vector<Moment> moments;
  std::set<std::string> reported;
  // The frames shown, held against the straight playback (replay_screen_after_frame).
  uint64_t checked = 0, wrong = 0;
  std::string first_wrong;
  // The script's own: when a stage began, the jumps before an action, what it expects, and each step's findings.
  uint64_t t0 = 0, press_frame = 0;
  size_t before = 0;
  int64_t want = -1;  // the place an action should go to (-1: none)
  double slow_rate = 0;  // frames a second in slow motion, by the clock
  uint64_t wait_t0 = 0, played = 0;  // replay-screen-wait: since when, and how many frames played before the jump
  uint64_t mark_t0 = 0;              // since when a press on waits for a mark ahead to be found
  float ui0 = 0, gone_ui = -1;       // replay-screen-bar: the bar's own clock (ui_now) at the wait's start, and when it went
  bool slow_on = false;
  std::string want_name;
  float want_x = 0;
  struct Finding {
    bool ok = true;
    std::string note;
    void add(bool good, const std::string &s) {
      ok = ok && good;
      note += (note.empty() ? "" : "; ") + s;
    }
  } wait, keys, pad, mouse, speed, bar, start;
  std::string shot_wait, shot_keys, shot_bar, shot_start;
};
Probe g;

std::string step_name(const char *base) { return std::string(base) + g.tail; }

// The game's set for a phase, and its options; else why not.
bool options_for(int phase, const Options &options, Options &o, std::filesystem::path &set, std::string &why) {
  o = options;
  const char *id = phase == kReplayScreenBlkPhase ? "ibarablk" : phase == kReplayScreenPinkPhase ? "pinkswts" : "ibara";
  g.game = game_by_id(id);
  if (!g.game) {
    why = std::string("this program has no game ") + id;
    return false;
  }
  if (phase == kReplayScreenPhase) {
    set = *options.game;
    return true;
  }
  std::error_code ec;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  const std::filesystem::path zip =
      roms && *roms ? path_from_utf8(roms) / (std::string(g.game->mame_set) + ".zip") : std::filesystem::path();
  if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
    why = zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                      : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms;
    return false;
  }
  o.game.reset();
  o.play = id;
  o.roms = {{id, zip}};
  set = zip;
  return true;
}

// The credit, recorded from power-on and kept in `data`'s replays folder as the program keeps one; its straight
// playback and moments in g.
bool record(const std::filesystem::path &set, const std::filesystem::path &data, std::string &why) {
  RomSetResult rs = read_rom_set(set, g.game);
  if (!rs.problems.empty()) {
    why = "its set could not be read: " + describe(rs.problems);
    return false;
  }
  const ibara::Game *mg = ibara::find_game(g.game->mame_set);
  if (!mg) {
    why = "the machine does not know it";
    return false;
  }
  std::unique_ptr<ibara::Machine> pm;
  const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats
  try {
    pm = std::make_unique<ibara::Machine>(
        ibara::Roms::from_files(std::move(rs.files.data[0]), std::move(rs.files.data[1]), std::move(rs.files.data[2]),
                                rs.files.data[3], *mg),
        clock);
  } catch (const std::exception &e) {
    why = e.what();
    return false;
  }
  ibara::Machine &m = *pm;
  m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(m);
  Replay r;
  r.begin(g.game->id, clock, m.eeprom());
  r.cpu_timing = m.cpu_timing();
  MomentWatch watch;
  watch.reset(g.game->id);
  g.ram = {m.ram_crc()};
  g.picture = {m.picture_crc()};
  g.moments.clear();
  uint64_t continue_at = 0, stop_at = kCoinAt + kGiveUp;
  while (m.frame() < stop_at) {
    const uint64_t f = m.frame() + 1;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      bool down = f >= kCoinAt && ach_play_held(button, f - kCoinAt);
      if (continue_at && f >= continue_at && f < continue_at + 6) down = down || button == ibara::Button::coin1;
      if (continue_at && f >= continue_at + 40 && f < continue_at + 46) down = down || button == ibara::Button::start1;
      m.set_button(button, down);
    }
    r.note(m);
    m.run_frame();
    g.ram.push_back(m.ram_crc());
    g.picture.push_back(m.picture_crc());
    const size_t was = g.moments.size();
    watch.after_frame(m, g.moments);
    for (size_t i = was; i < g.moments.size(); ++i) {
      if (g.moments[i].kind == MomentKind::kBoss) stop_at = std::min(stop_at, m.frame() + kAfterBoss);
      if (g.moments[i].kind == MomentKind::kGameOver) continue_at = m.frame() + kOutBeforeCoin;
    }
  }
  r.recorded = "2026-12-18T06:12:00";
  const HudText hud = find_hud(m.work_ram());
  r.stage = hud.stage;
  r.score = hud.found ? hud.score1 : -1;
  r.end_ram = m.ram_crc();
  r.end_picture = m.picture_crc();
  std::vector<uint32_t> upright(static_cast<size_t>(ibara::Machine::kScreenWidth) * ibara::Machine::kScreenHeight);
  constexpr int SW = ibara::Machine::kScreenWidth, SH = ibara::Machine::kScreenHeight;
  for (int y = 0; y < SW; ++y)
    for (int x = 0; x < SH; ++x) upright[static_cast<size_t>(y) * SH + x] = m.screen()[static_cast<size_t>(x) * SW + (SW - 1 - y)];
  std::filesystem::path written;
  if (std::string e = save_replay(replays_dir(data, g.game->id), r, upright, written); !e.empty()) {
    why = "the replay could not be written: " + e;
    return false;
  }
  g.replay = written;
  g.frames = r.frames;
  return true;
}

void replay_screen_run(SelftestRun &run, int phase) {
  g = Probe{};
  g.phase = phase;
  g.tail = phase == kReplayScreenBlkPhase ? "-blk" : phase == kReplayScreenPinkPhase ? "-pink" : "";
  auto all = [&](bool ok, const std::string &note) {
    for (const char *s : kSteps) run.log.steps.push_back({step_name(s), ok, "", note});
  };
  Options o;
  std::filesystem::path set;
  std::string why;
  if (!options_for(phase, run.options, o, set, why)) {
    all(why.rfind("skipped", 0) == 0, why);
    return;
  }
  // A data folder of its own, the guide done, with the art its game's group cut.
  std::error_code ec;
  const std::string name = "selftest-replay-screen" + g.tail;
  const std::filesystem::path d = run.options.data / name;
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, g.game->id) / "cache", ec);
  const std::filesystem::path art =
      game_dir(phase == kReplayScreenPhase ? run.art : run.options.data / (phase == kReplayScreenBlkPhase ? "selftest-blk" : "selftest-pink"),
               g.game->id) / "cache";
  for (const auto &f : std::filesystem::directory_iterator(art, ec))
    std::filesystem::copy_file(f.path(), game_dir(d, g.game->id) / "cache" / f.path().filename(), ec);
  Settings watched = run.guided;
  watched.enemy_bullets = EnemyBullets::kOutline;  // replay-screen-marks
  save_settings(d, watched);
  if (!record(set, d, why)) {
    all(false, "the credit could not be recorded: " + why);
    return;
  }
  Options s = o;
  s.selftest_phase = phase;
  s.log = &run.log;
  s.data = d;
  {
    App app(std::move(s));
    app.run();
  }
  for (const char *st : kSteps)
    if (!g.reported.count(step_name(st)))
      run.log.steps.push_back({step_name(st), false, "", "the start did NOT get to it (see selftest-phase-" + std::to_string(phase) + ")"});
  g = Probe{};
}

}  // namespace

void App::replay_screen_after_frame(uint64_t frame) {
  if (g.phase == 0 || opt_.selftest_phase != g.phase || !player_ || !machine_ || mode_ != Mode::kGame) return;
  if (frame >= g.ram.size()) return;
  ++g.checked;
  if (machine_->ram_crc() != g.ram[frame] || machine_->picture_crc() != g.picture[frame]) {
    ++g.wrong;
    if (g.first_wrong.empty())
      g.first_wrong = "frame " + std::to_string(frame) + ": " +
                      (machine_->ram_crc() != g.ram[frame] ? "work RAM" : "the picture") + " NOT the straight playback's";
  }
}

namespace {
struct ReplayScreenSteps;
}  // namespace

template <>
void App::group_steps<ReplayScreenSteps>() {
  auto &S_ = st_->script;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto report = [this](const char *base, const Probe::Finding &f, const std::string &shot) {
    const std::string n = step_name(base);
    g.reported.insert(n);
    st_->log->steps.push_back({n, f.ok, shot, f.note.empty() ? "nothing was checked" : f.note});
  };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want || st_->stage_frames > 200) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // A mouse event, at a point on the canvas, as SDL gives one from the window.
  auto mouse = [this](SDL_EventType type, float cx, float cy, bool held) {
    const SDL_FPoint w = window_point(cx, cy);
    SDL_Event e{};
    e.type = type;
    if (type == SDL_EVENT_MOUSE_MOTION) {
      e.motion.timestamp = SDL_GetTicksNS();
      e.motion.windowID = SDL_GetWindowID(window_);
      e.motion.x = w.x;
      e.motion.y = w.y;
      e.motion.state = held ? SDL_BUTTON_LMASK : 0;
    } else {
      e.button.timestamp = SDL_GetTicksNS();
      e.button.windowID = SDL_GetWindowID(window_);
      e.button.button = SDL_BUTTON_LEFT;
      e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
      e.button.clicks = 1;
      e.button.x = w.x;
      e.button.y = w.y;
    }
    SDL_PushEvent(&e);
  };
  // Before an action that should jump: the jumps so far, the frame, the time.
  auto before = [this] {
    g.before = st_->jumps.size();
    g.press_frame = machine_ ? machine_->frame() : 0;
    g.t0 = SDL_GetTicksNS();
    g.want = -1;
  };
  // Until a jump came after it (or the worker's time ran out).
  auto until_jump = [&] {
    S_.push_back([this] {
      SDL_DelayNS(2'000'000);  // the loop need not spin while the worker gets there
      return st_->jumps.size() > g.before || seconds_since(g.t0) > kJumpWait || mode_ != Mode::kGame || replay_done_;
    });
  };
  // The jump that came: at the place it should be, the straight playback's there, its picture shown.
  auto judge = [this](Probe::Finding &f, const std::string &what, bool from_press, int64_t step) {
    if (st_->jumps.size() <= g.before) {
      const ReplayBarView v = replay_bar_view();
      f.add(false, what + ": NO jump came in " + std::to_string(static_cast<int>(seconds_since(g.t0))) + " s (the board at " +
                       std::to_string(machine_ ? machine_->frame() : 0) + (mode_ == Mode::kGame ? " in play" : " NOT in play") +
                       ", the worker at " + std::to_string(replay_seek_ ? replay_seek_->reached() : 0) +
                       (replay_seek_ && replay_seek_->done() ? " (done)" : "") + (replay_seek_ && !replay_seek_->problem().empty() ? " (" + replay_seek_->problem() + ")" : "") +
                       "; the place " + (bar_.has_target ? std::to_string(bar_.target) : std::string("none")) +
                       (bar_.committed ? ", let go" : ", NOT let go") + (bar_.shown_once ? ", shown" : ", NOT shown") +
                       (v.waiting ? ", waiting" : "") + ")");
      return;
    }
    const SelfTest::Jump &j = st_->jumps.back();
    std::string wrong;
    const int64_t want = g.want >= 0 ? g.want : static_cast<int64_t>(j.from) + step;
    if (from_press && (j.from < g.press_frame || j.from > g.press_frame + 2))
      wrong += ", asked from frame " + std::to_string(j.from) + " NOT where it stood (" + std::to_string(g.press_frame) + ")";
    if (static_cast<int64_t>(j.target) != want) wrong += ", asked for " + std::to_string(j.target) + " NOT " + std::to_string(want);
    if (j.frame != j.target) wrong += ", the board at " + std::to_string(j.frame) + " NOT at the place asked for";
    if (j.frame >= g.ram.size() || j.ram != g.ram[j.frame]) wrong += ", work RAM NOT the straight playback's";
    if (j.frame >= g.picture.size() || j.picture != g.picture[j.frame]) wrong += ", the picture NOT the straight playback's";
    if (!j.shown) wrong += ", the picture shown NOT made from the board's";
    char t[32];
    std::snprintf(t, sizeof t, "%.2f s", j.seconds);
    f.add(wrong.empty(), what + ": " + std::to_string(j.from) + " -> " + std::to_string(j.frame) + " in " + t +
                             (wrong.empty() ? ", the straight playback's frame" : wrong));
  };
  // The canvas as drawn now, the words drawn on it recorded.
  auto measured = [this](std::vector<uint8_t> &rgb, int &w, int &h) {
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    std::vector<InkBox> boxes = std::move(log.boxes);
    log.boxes.clear();
    if (!read_canvas(rgb, w, h)) rgb.clear();
    present();
    return boxes;
  };
  // Words in the game's face are drawn (and logged) in capitals, so the match ignores ASCII case.
  auto drawn = [](const std::vector<InkBox> &boxes, const std::string &s) {
    auto up = [](std::string t) {
      for (char &c : t) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
      }
      return t;
    };
    const std::string want = up(s);
    return std::any_of(boxes.begin(), boxes.end(),
                       [&](const InkBox &b) { return up(b.text).find(want) != std::string::npos; });
  };
  // The board's picture on the screen, as the picture alone draws it (no mark, no bar): the pixels of the footprint
  // that differ from the canvas `rgb`.
  auto covered = [this](const std::vector<uint8_t> &rgb, int w, int h) -> long {
    std::vector<uint8_t> plain;
    int pw = 0, ph = 0;
    SDL_SetRenderTarget(renderer_, canvas_);
    screen_.draw(renderer_, game_tex_, settings_, canvas_w_, canvas_h_);
    if (!read_canvas(plain, pw, ph) || pw != w || ph != h || rgb.size() != plain.size()) return -1;
    const ScreenLayout l = layout_screen(settings_, w, h);
    long n = 0;
    for (int y = std::max(0, static_cast<int>(l.footprint.y)); y < std::min(h, static_cast<int>(l.footprint.y + l.footprint.h)); ++y)
      for (int x = std::max(0, static_cast<int>(l.footprint.x)); x < std::min(w, static_cast<int>(l.footprint.x + l.footprint.w)); ++x) {
        const size_t i = (static_cast<size_t>(y) * w + x) * 3;
        n += rgb[i] != plain[i] || rgb[i + 1] != plain[i + 1] || rgb[i + 2] != plain[i + 2];
      }
    return n;
  };

  // The art, and the title menu.
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && game_ && mode_ == Mode::kMenu; });
  S_.push_back(wait(30));
  select_entry(2);  // Replays
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(20));
  // replay-screen-start, first part: the page before the replay has played to its end.
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const auto boxes = measured(rgb, w, h);
    const bool page = ui_->page() == Page::kReplays && replays_.size() == 1;
    const ReplayEntry *e = page ? &replays_[0] : nullptr;
    // The list's second line as it has always been set: the stage's name where the replay has one (Black Label's
    // screen gives none), then the score.
    std::string sub = e ? e->head.stage : "";
    if (e && e->head.score >= 0) sub += (sub.empty() ? "" : "   ") + shown_score(e->head.score);
    const bool stage_score = e && e->head.score >= 0 && drawn(boxes, sub);
    const std::string which = e && e->head.stage.empty() ? "its score (it has no stage name)" : "its stage and score";
    g.start.add(page, page ? "the Replays page lists the credit" : "NOT on the Replays page with the one replay");
    g.start.add(stage_score, stage_score ? which + " shown as ever (" + sub + ")" : which + " NOT shown (" + sub + ")");
    const bool first = !sel_marks_known_ && drawn(boxes, tr(S::kReplayFromStart)) && drawn(boxes, tr(S::kReplayStartAt));
    g.start.add(first, first ? "before it has played to its end: it starts at its beginning, and says it will offer more"
                             : "before it has played to its end it does NOT say it starts at its beginning");
    const std::vector<std::string> wrong = ink_problems(boxes, w, h);
    g.start.add(wrong.empty(), wrong.empty() ? "its words clear of each other" : "its words: " + wrong.front());
    return true;
  });
  // Watch it, at the board's own rate as a player does (not a frame a loop as fast as it goes, which would outrun the
  // seek's worker as no player's board does).
  S_.push_back([this] {
    real_timing_ = true;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] { return (player_ && mode_ == Mode::kGame && replay_seek_) || st_->stage_frames > 200; });
  S_.push_back(wait(10));

  // replay-screen-wait: a place far past the worker, clicked on the bar.
  S_.push_back([=, this] {
    mouse(SDL_EVENT_MOUSE_MOTION, static_cast<float>(canvas_w_) / 2, static_cast<float>(canvas_h_) - 10, false);
    return true;
  });
  S_.push_back([this] { return (bar_alpha() >= 1 && ui_->replay_bar_track().w > 0) || st_->stage_frames > 400; });
  S_.push_back(wait(2));
  S_.push_back([=, this] {
    before();
    const SDL_FRect t = ui_->replay_bar_track();
    const uint64_t to = std::min<uint64_t>(g.frames - 10, (replay_seek_ ? replay_seek_->reached() : 0) + 1800);
    const float frac = static_cast<float>(to) / static_cast<float>(g.frames);
    g.want_x = t.x + t.w * frac;
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, g.want_x, t.y + t.h / 2, true);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP, g.want_x, t.y + t.h / 2, false);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const uint64_t at = machine_ ? machine_->frame() : 0;
    const auto boxes = measured(rgb, w, h);
    const ReplayBarView v = replay_bar_view();
    g.want = static_cast<int64_t>(v.target);
    const bool says = v.waiting && drawn(boxes, tr(S::kBarNotReached));
    g.wait.add(says, says ? "frame " + std::to_string(v.target) + " asked for with the worker at " +
                                std::to_string(v.reached) + ": the bar says it is not reached yet"
                          : std::string("the bar does NOT say the place is not reached yet (") +
                                (v.has_target ? "waiting " + std::string(v.waiting ? "yes" : "no") : "no place asked for") + ")");
    g.shot_wait = "replay-screen-waiting" + g.tail + ".png";
    if (!rgb.empty()) write_png(st_->out / g.shot_wait, rgb, w, h);
    g.press_frame = at;
    g.want_x = static_cast<float>(v.reached);  // the worker's frame then, for its speed
    return true;
  });
  // The frames played while it waits, counted until the jump (after it the frame is the place's): watched every loop
  // from the frame noted above, on a clock of its own, for up to ten seconds, so a PC slowed by many groups at once
  // (a few frames a second) is given the time it needs.
  S_.push_back([this] {
    g.wait_t0 = SDL_GetTicksNS();
    g.played = 0;
    return true;
  });
  S_.push_back([this] {
    SDL_DelayNS(2'000'000);
    if (st_->jumps.size() > g.before || !machine_) return true;
    const uint64_t at = machine_->frame();
    if (at > g.press_frame) g.played = std::max(g.played, at - g.press_frame);
    return g.played >= 30 || seconds_since(g.wait_t0) >= 10.0;
  });
  S_.push_back([this] {
    const bool plays = g.played >= 10;
    char t[64];
    std::snprintf(t, sizeof t, " (%llu frames in %.2f s)", static_cast<unsigned long long>(g.played),
                  seconds_since(g.wait_t0));
    g.wait.add(plays, (plays ? "the replay plays on meanwhile" : "the replay did NOT play on while it waited") +
                          std::string(t));
    return true;
  });
  until_jump();
  S_.push_back([=, this] {
    const double s = seconds_since(g.t0);
    char t[96];
    std::snprintf(t, sizeof t, "the worker played %.0f frames a second meanwhile",
                  (static_cast<double>(replay_seek_ ? replay_seek_->reached() : 0) - g.want_x) / std::max(0.001, s));
    g.wait.add(true, t);
    judge(g.wait, "gone there once reached", false, 0);
    report("replay-screen-wait", g.wait, g.shot_wait);
    return true;
  });

  // replay-screen-keys.
  auto key_jump = [&](SDL_Scancode sc, const std::string &what, int64_t step) {
    S_.push_back([this, sc, before] {
      before();
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    until_jump();
    S_.push_back([=, this] {
      judge(g.keys, what, true, step);
      return true;
    });
    S_.push_back(wait(3));
  };
  key_jump(SDL_SCANCODE_RIGHT, "Right", static_cast<int64_t>(kReplaySkip));
  key_jump(SDL_SCANCODE_LEFT, "Left", -static_cast<int64_t>(kReplaySkip));
  // Held: on by five seconds at once, then more.
  S_.push_back([this, before] {
    before();
    push_key(window_, SDL_SCANCODE_RIGHT, true);
    return true;
  });
  S_.push_back(wait(72));  // 1.2 s of the menus' clock (60 loops a second under the self-test)
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_RIGHT, false);
    return true;
  });
  until_jump();
  S_.push_back([=, this] {
    if (st_->jumps.size() > g.before) {
      const SelfTest::Jump &j = st_->jumps.back();
      const uint64_t went = j.target - std::min(j.target, j.from);
      const bool far = j.target > j.from && went >= 4 * kReplaySkip && went % kReplaySkip == 0;
      g.keys.add(far || j.target == g.frames, "Right held 1.2 s went on " + std::to_string(went) + " frames" +
                                                  (far ? " (steps of five seconds, more than taps would)" : " (NOT far enough)"));
      g.want = static_cast<int64_t>(j.target);
    }
    judge(g.keys, "Right held", true, 0);
    return true;
  });
  S_.push_back(wait(3));
  // The marks: back, then on, each named.
  auto mark_jump = [&](SDL_Scancode sc, SDL_GamepadButton pb, Probe::Finding *f, const std::string &what, int dir) {
    if (dir > 0) {
      // On to the next mark: first until the worker has found one ahead (it plays a few times faster than the replay
      // shown), so the press must go mark to mark rather than say there is none yet.
      S_.push_back([this] {
        // (and a second past it: a place the worker has only just reached is still "not ready yet" for a moment)
        if (g.mark_t0 == 0) g.mark_t0 = SDL_GetTicksNS();
        const std::vector<ReplayMark> marks = seek_marks();
        const int i = mark_from(marks, bar_base(), 1);
        const bool ready = (i >= 0 && replay_seek_ && replay_seek_->reached() > marks[static_cast<size_t>(i)].frame + 60) || !replay_seek_ ||
                           replay_seek_->done() || seconds_since(g.mark_t0) > 60.0;
        if (ready) g.mark_t0 = 0;
        return ready;
      });
    }
    S_.push_back([=, this] {
      before();
      const std::vector<ReplayMark> marks = seek_marks();
      const int i = mark_from(marks, bar_base(), dir);
      g.want = i >= 0 ? static_cast<int64_t>(marks[static_cast<size_t>(i)].frame) : -1;
      g.want_name = i >= 0 ? replay_mark_name(marks[static_cast<size_t>(i)]) : bar_no_mark(dir);
      if (sc != SDL_SCANCODE_UNKNOWN) {
        push_key(window_, sc, true);
        push_key(window_, sc, false);
      } else if (st_->pad) {
        SDL_SetJoystickVirtualButton(st_->pad, pb, true);
      }
      return true;
    });
    S_.push_back([=, this] {
      if (st_->pad && sc == SDL_SCANCODE_UNKNOWN && st_->stage_frames == 2) SDL_SetJoystickVirtualButton(st_->pad, pb, false);
      return st_->stage_frames >= 3;
    });
    S_.push_back([=, this] {
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const auto boxes = measured(rgb, w, h);
      // With no mark that way, the seeker may finish between the press and here: either wording is right then.
      const bool none = g.want < 0 && (bar_.label == tr(S::kBarNoMark) || bar_.label == tr(S::kBarNoMarkYet));
      const bool named = (bar_.label == g.want_name || none) && drawn(boxes, bar_.label);
      f->add(named, what + (named ? " named \"" + bar_.label + "\" on the bar"
                                  : " NOT named \"" + g.want_name + "\" (\"" + bar_.label + "\")"));
      if (f == &g.keys && g.shot_keys.empty() && g.want >= 0 && !rgb.empty()) {
        g.shot_keys = "replay-screen-mark" + g.tail + ".png";
        write_png(st_->out / g.shot_keys, rgb, w, h);
      }
      return true;
    });
    S_.push_back([this] { return g.want < 0 || st_->jumps.size() > g.before || seconds_since(g.t0) > kJumpWait; });
    S_.push_back([=, this] {
      if (g.want >= 0)
        judge(*f, what, false, 0);
      else if (dir > 0)
        f->add(false, what + ": NO mark ahead was found to go to (the worker at " +
                          std::to_string(replay_seek_ ? replay_seek_->reached() : 0) + ")");
      else
        f->add(st_->jumps.size() == g.before, what + ": no mark that way, and NO jump");
      return true;
    });
    S_.push_back(wait(3));
  };
  mark_jump(SDL_SCANCODE_PAGEUP, SDL_GAMEPAD_BUTTON_INVALID, &g.keys, "Page Up", -1);
  mark_jump(SDL_SCANCODE_PAGEDOWN, SDL_GAMEPAD_BUTTON_INVALID, &g.keys, "Page Down", 1);
  S_.push_back([=, this] {
    report("replay-screen-keys", g.keys, g.shot_keys);
    return true;
  });

  // replay-screen-pad: the d-pad, then the shoulder buttons.
  S_.push_back([this, before] {
    before();
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true);
    return true;
  });
  S_.push_back([this] {
    if (st_->stage_frames < 3) return false;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, false);
    return true;
  });
  until_jump();
  S_.push_back([=, this] {
    g.pad.add(st_->pad != nullptr, st_->pad ? "the self-test's pad" : "NO virtual pad");
    judge(g.pad, "the d-pad right", true, static_cast<int64_t>(kReplaySkip));
    return true;
  });
  S_.push_back(wait(3));
  mark_jump(SDL_SCANCODE_UNKNOWN, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, &g.pad, "LB", -1);
  mark_jump(SDL_SCANCODE_UNKNOWN, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, &g.pad, "RB", 1);
  S_.push_back([=, this] {
    report("replay-screen-pad", g.pad, "");
    return true;
  });

  // replay-screen-mouse: over the track, then pressed and dragged back.
  S_.push_back([=, this] {
    const SDL_FRect t = ui_->replay_bar_track();
    g.want_x = t.x + t.w * 0.30f;
    mouse(SDL_EVENT_MOUSE_MOTION, g.want_x, t.y + t.h / 2, false);
    return true;
  });
  S_.push_back(wait(3));
  S_.push_back([=, this] {
    const bool over = bar_.hover && std::abs(bar_.hover_x - g.want_x) <= 2;
    g.mouse.add(over, over ? "the pointer over the track is seen where it is" : "the pointer over the track NOT seen there (" +
                                                                                     std::to_string(bar_.hover_x) + " for " +
                                                                                     std::to_string(g.want_x) + ")");
    before();
    const SDL_FRect t = ui_->replay_bar_track();
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, g.want_x, t.y + t.h / 2, true);
    return true;
  });
  S_.push_back(wait(3));
  S_.push_back([=, this] {
    const SDL_FRect t = ui_->replay_bar_track();
    mouse(SDL_EVENT_MOUSE_MOTION, t.x + t.w * 0.26f, t.y + t.h / 2, true);
    return true;
  });
  S_.push_back(wait(3));
  S_.push_back([=, this] {
    const SDL_FRect t = ui_->replay_bar_track();
    g.want_x = t.x + t.w * 0.22f;
    mouse(SDL_EVENT_MOUSE_MOTION, g.want_x, t.y + t.h / 2, true);
    return true;
  });
  S_.push_back(wait(3));
  S_.push_back([=, this] {
    const SDL_FRect t = ui_->replay_bar_track();
    const bool held = bar_.dragging && bar_.has_target && st_->jumps.size() == g.before;
    g.mouse.add(held, held ? "dragged, the place follows the pointer and nothing jumps until it is let go"
                           : "while dragged it did NOT hold the place without jumping");
    mouse(SDL_EVENT_MOUSE_BUTTON_UP, g.want_x, t.y + t.h / 2, false);
    const double want = std::clamp((g.want_x - t.x) / t.w, 0.0f, 1.0f) * static_cast<double>(g.frames);
    g.want = -1;
    g.press_frame = static_cast<uint64_t>(std::llround(want));
    return true;
  });
  until_jump();
  S_.push_back([=, this] {
    if (st_->jumps.size() > g.before) {
      const SDL_FRect t = ui_->replay_bar_track();
      const SelfTest::Jump &j = st_->jumps.back();
      const double pixel = static_cast<double>(g.frames) / std::max(1.0f, t.w);
      const bool under = std::abs(static_cast<double>(j.target) - static_cast<double>(g.press_frame)) <= 2 * pixel + 1;
      g.mouse.add(under, "let go over frame " + std::to_string(g.press_frame) + ": asked for " + std::to_string(j.target) +
                             (under ? "" : ", NOT the place under the pointer"));
      g.want = static_cast<int64_t>(j.target);
    }
    judge(g.mouse, "dragged and let go", false, 0);
    report("replay-screen-mouse", g.mouse, "");
    return true;
  });

  // replay-screen-speed: frame advance, a jump while stepping, slow motion, the pause menu.
  S_.push_back(wait(5));
  press(SDL_SCANCODE_END);  // frame advance: the board stops
  S_.push_back([this] {
    g.press_frame = machine_->frame();
    return true;
  });
  S_.push_back(wait(8));
  S_.push_back([this] {
    const bool still = stepping_ && machine_->frame() == g.press_frame;
    g.speed.add(still, still ? "frame advance stops the board" : "frame advance did NOT stop the board");
    return true;
  });
  press(SDL_SCANCODE_END);
  S_.push_back(wait(6));
  S_.push_back([this, before] {
    const bool one = machine_->frame() == g.press_frame + 1;
    g.speed.add(one, one ? "a press steps one frame" : "a press stepped " + std::to_string(machine_->frame() - g.press_frame) + " frames");
    before();
    push_key(window_, SDL_SCANCODE_RIGHT, true);
    push_key(window_, SDL_SCANCODE_RIGHT, false);
    return true;
  });
  until_jump();
  S_.push_back([=, this] {
    judge(g.speed, "Right while stepping", true, static_cast<int64_t>(kReplaySkip));
    g.press_frame = machine_->frame();
    return true;
  });
  S_.push_back(wait(8));
  S_.push_back([this] {
    const bool still = stepping_ && machine_->frame() == g.press_frame;
    g.speed.add(still, still ? "and stays still there" : "it did NOT stay still after the jump");
    return true;
  });
  press(SDL_SCANCODE_END);
  S_.push_back(wait(6));
  S_.push_back([this] {
    const bool one = machine_->frame() == g.press_frame + 1;
    g.speed.add(one, one ? "a press steps one frame from it" : "a press there stepped " + std::to_string(machine_->frame() - g.press_frame));
    return true;
  });
  press(SDL_SCANCODE_DELETE);  // slow motion
  S_.push_back([this] {
    g.press_frame = machine_->frame();
    g.t0 = SDL_GetTicksNS();
    return true;
  });
  S_.push_back([] {
    SDL_DelayNS(2'000'000);
    return seconds_since(g.t0) >= 1.0;
  });
  S_.push_back([this] {
    g.slow_rate = static_cast<double>(machine_->frame() - g.press_frame) / seconds_since(g.t0);
    g.slow_on = slow_ && !stepping_;
    return true;
  });
  press(SDL_SCANCODE_DELETE);  // slow motion off: the board's own speed, measured the same way to compare
  S_.push_back([this] {
    g.press_frame = machine_->frame();
    g.t0 = SDL_GetTicksNS();
    return true;
  });
  S_.push_back([] {
    SDL_DelayNS(2'000'000);
    return seconds_since(g.t0) >= 1.0;
  });
  S_.push_back([this] {
    // Half the board's 60 frames a second by the clock, or about half of what it plays at full speed just after.
    // On a PC too busy to play at full speed at all (the gate runs every group at once) the loop comes round a few
    // times a second and the frames a loop are capped, so the clock says nothing: then only that it is on and slower
    // than full speed is asked.
    const double full = static_cast<double>(machine_->frame() - g.press_frame) / seconds_since(g.t0);
    const double m = std::min(60.0, full), s = g.slow_rate;
    const bool timed = full >= 45;
    const bool by_clock = s >= 20 && s <= 40, by_full = s >= 0.35 * m && s <= 0.7 * m;
    const bool half = g.slow_on && !slow_ && s <= 40 && (!timed || by_clock || by_full);
    char t[200];
    std::snprintf(t, sizeof t, "slow motion ran %.1f frames a second, full speed %.1f just after", s, full);
    g.speed.add(half, t + std::string(!timed ? " (the PC too busy to time it; on, and no faster than 40)"
                                      : half ? " (about half)"
                                             : " (NOT half)"));
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back([this] {
    g.press_frame = machine_->frame();
    g.before = st_->jumps.size();
    push_key(window_, SDL_SCANCODE_RIGHT, true);
    push_key(window_, SDL_SCANCODE_RIGHT, false);
    return true;
  });
  S_.push_back(wait(12));
  S_.push_back([this] {
    const bool held = mode_ == Mode::kMenu && ui_->page() == Page::kPause && machine_->frame() == g.press_frame &&
                      st_->jumps.size() == g.before && !bar_.has_target;
    g.speed.add(!slow_, slow_ ? "slow motion did NOT go off" : "slow motion off again");
    g.speed.add(held, held ? "under the pause menu the board and the bar stand still (Right moves the menu)"
                           : "under the pause menu the board or the bar did NOT stand still");
    ui_->set_selection(Page::kPause, 0);  // Resume
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    g.t0 = SDL_GetTicksNS();
    return true;
  });
  S_.push_back([] {
    SDL_DelayNS(2'000'000);
    return seconds_since(g.t0) >= 0.5;
  });
  S_.push_back([=, this] {
    const bool on = mode_ == Mode::kGame && machine_->frame() > g.press_frame;
    g.speed.add(on, on ? "Resume: it plays on" : "it did NOT play on after Resume");
    report("replay-screen-speed", g.speed, "");
    return true;
  });

  // replay-screen-bar: once the worker is done, pictures of the bar shown and away, wide and upright.
  S_.push_back([this] {
    g.t0 = SDL_GetTicksNS();
    return true;
  });
  S_.push_back([this] { return (replay_seek_ && replay_seek_->done()) || seconds_since(g.t0) > kDoneWait; });
  auto show_bar = [&](float frac) {
    S_.push_back([=, this] {
      push_key(window_, SDL_SCANCODE_LSHIFT, true);
      push_key(window_, SDL_SCANCODE_LSHIFT, false);
      return true;
    });
    S_.push_back([this] { return bar_alpha() >= 1 || st_->stage_frames > 400; });
    S_.push_back([=, this] {
      // The pointer over a mark (a boss's if there is one), so its tip shows too.
      const std::vector<ReplayMark> marks = seek_marks();
      float f = frac;
      g.want_name.clear();
      for (const ReplayMark &m : marks)
        if (m.kind == MarkKind::kBoss || m.kind == MarkKind::kMidBoss) {
          f = static_cast<float>(m.frame) / static_cast<float>(g.frames);
          g.want_name = replay_mark_name(m);
        }
      const SDL_FRect t = ui_->replay_bar_track();
      mouse(SDL_EVENT_MOUSE_MOTION, t.x + t.w * f, t.y + t.h / 2, false);
      return true;
    });
    S_.push_back(wait(3));
  };
  auto bar_picture = [&](const std::string &file, bool tall, bool handheld = false) {
    S_.push_back([=, this] {
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const auto boxes = measured(rgb, w, h);
      const bool wrote = !rgb.empty() && write_png(st_->out / file, rgb, w, h);
      const std::string where = tall ? "upright" : handheld ? "at 1280 x 800, a pad in use" : "wide";
      std::string missing;
      for (const std::string &s : {std::string("/  ") + shown_length(static_cast<double>(g.frames) / kReplayRate),
                                   std::string(tr(S::kBarBoss)), std::string(tr(S::kBarLifeLost)), std::string(tr(S::kBarExtend)),
                                   std::string(tr(S::kBarStage)), std::string(tr(S::kBarMarks))})
        if (!drawn(boxes, s)) missing += (missing.empty() ? "" : ", ") + s;
      g.bar.add(missing.empty() && wrote, where + ": its times, legend and keys drawn" +
                                               (missing.empty() ? "" : std::string(" BUT NOT ") + missing) + (wrote ? "" : "; NO picture"));
      // The bar's own words (the rest of the screen is other steps' to measure).
      std::vector<InkBox> bars;
      for (const InkBox &b : boxes)
        if (b.region.rfind("the replay bar", 0) == 0) bars.push_back(b);
      std::vector<std::string> wrong = ink_problems(bars, w, h);
      if (handheld) {
        // A handheld's screen: no capitals under kLeastCap, and the pad's buttons named for the marks.
        for (const InkBox &b : bars) {
          if (b.cap > 0 && b.cap < kLeastCap - 0.25f)
            wrong.push_back("\"" + b.text + "\" its capitals " + std::to_string(b.cap) + " px high");
          if (const std::string k = selftest::key_named(b.text); !k.empty())
            wrong.push_back("\"" + b.text + "\" names the key " + k + " with a pad in use");
        }
        if (!drawn(bars, "LB RB")) wrong.push_back("the marks' buttons NOT named LB RB");
        // Nor anywhere else on the screen (the replay's plate, the gadgets).
        for (const InkBox &b : boxes)
          if (const std::string k = selftest::key_named(b.text); !k.empty() && b.region.rfind("the replay bar", 0) != 0)
            wrong.push_back("\"" + b.text + "\" names the key " + k + " with a pad in use");
      }
      g.bar.add(wrong.empty() && !bars.empty(), where + ": " + std::to_string(bars.size()) + " lines of words in it" +
                                                     (wrong.empty() ? std::string(", inside it and clear of each other") +
                                                                          (handheld ? ", capitals at least 12 px, LB RB named" : "")
                                                                    : ", BUT " + wrong.front()));
      // The pointer's tip: the mark under it named inside the bar (so it covers nothing beside or below the picture).
      if (!g.want_name.empty()) {
        std::vector<InkBox> tip;
        for (const InkBox &b : bars)
          if (b.region == "the replay bar's tip") tip.push_back(b);
        const SDL_FRect br = Ui::replay_bar_rect(w, h);
        const bool inside = !tip.empty() && std::all_of(tip.begin(), tip.end(), [&](const InkBox &b) {
          return b.ink.y >= br.y && b.ink.y + b.ink.h <= br.y + br.h;
        });
        const bool named = inside && drawn(tip, g.want_name);
        g.bar.add(named, where + ": the pointer's tip " + (named ? "names \"" + g.want_name + "\" inside the bar"
                                                                 : "does NOT name \"" + g.want_name + "\" inside the bar"));
      }
      if (tall) {
        const ScreenLayout l = layout_screen(settings_, w, h);
        const SDL_FRect b = Ui::replay_bar_rect(w, h);
        const bool clear = l.bands && b.y >= l.footprint.y + l.footprint.h;
        g.bar.add(clear, clear ? "upright it lies in the band below the picture, over none of it"
                               : "upright it lies OVER the picture");
      }
      if (!tall && !handheld) g.shot_bar = file;
      return true;
    });
  };
  auto away = [&](bool tall) {
    S_.push_back([this] {
      g.t0 = SDL_GetTicksNS();
      g.ui0 = ui_now();
      g.gone_ui = -1;
      return true;
    });
    // Waited by the bar's own clock: under the self-test ui_now counts loops, 60 to a second, so on a PC starved by the
    // other groups (the gate runs them all at once) its 3 s come in many more of the wall clock's (once over 12 s). The
    // wall clock only stops a hang.
    S_.push_back([this] {
      const float ui = ui_now() - g.ui0;
      if (bar_alpha() <= 0 && g.gone_ui < 0) g.gone_ui = ui;
      return (bar_alpha() <= 0 && ui > 1) || ui > 6 || seconds_since(g.t0) > 90;
    });
    S_.push_back(wait(2));
    S_.push_back([=, this] {
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      render();
      const bool read = read_canvas(rgb, w, h);
      const long n = read ? covered(rgb, w, h) : -1;
      present();
      const std::string where = tall ? "upright" : "wide";
      // Gone within its 3 s and 0.35 s of fading (app_replay_bar.cpp) of the last touch, which came before the wait.
      const bool in_time = g.gone_ui >= 0 && g.gone_ui <= 4.0f;
      char t[96];
      std::snprintf(t, sizeof t, "%.1f s of its clock (%.1f s by the wall's)", g.gone_ui < 0 ? ui_now() - g.ui0 : g.gone_ui,
                    seconds_since(g.t0));
      g.bar.add(n == 0 && bar_alpha() <= 0 && in_time,
                where + ": away " + (g.gone_ui < 0 ? std::string("NOT within ") : in_time ? "" : "only after ") + t +
                    " after the last touch, " +
                                                (n == 0 ? std::string("every pixel of the board's picture as the picture alone draws it")
                                                        : n < 0 ? std::string("the picture could NOT be read")
                                                                : std::to_string(n) + " of its pixels COVERED"));
      return true;
    });
  };
  S_.push_back([=, this] {
    const std::vector<ReplayMark> want = replay_marks(g.moments), have = seek_marks();
    const bool same = replay_seek_ && replay_seek_->done() && want == have;
    int kinds[5] = {};
    for (const ReplayMark &m : have) ++kinds[static_cast<int>(m.kind)];
    g.bar.add(same && !have.empty(), std::to_string(have.size()) + " marks (" + std::to_string(kinds[0]) + " stages, " +
                                         std::to_string(kinds[1]) + " bosses, " + std::to_string(kinds[2]) + " mid-bosses, " +
                                         std::to_string(kinds[3]) + " lives lost, " + std::to_string(kinds[4]) + " extends)" +
                                         (same ? ", those of the straight playback" : ", NOT those of the straight playback"));
    return true;
  });
  show_bar(0.5f);
  bar_picture("replay-screen-bar" + g.tail + ".png", false);
  away(false);
  S_.push_back([this] {
    test_canvas_ = {1080, 1920};
    render();
    present();
    return true;
  });
  S_.push_back(wait(3));
  away(true);
  show_bar(0.5f);
  bar_picture("replay-screen-bar-upright" + g.tail + ".png", true);
  // A handheld's 1280 x 800, a pad the last pressed (A, which only shows the bar).
  S_.push_back([this] {
    test_canvas_ = {1280, 800};
    render();
    present();
    return true;
  });
  S_.push_back(wait(3));
  show_bar(0.5f);
  S_.push_back([this] {
    if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    if (st_->stage_frames < 3) return false;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    return true;
  });
  S_.push_back(wait(4));
  bar_picture("replay-screen-bar-handheld" + g.tail + ".png", false, true);
  S_.push_back([this] {
    test_canvas_ = {1920, 1080};
    render();
    present();
    return true;
  });
  S_.push_back([=, this] {
    report("replay-screen-bar", g.bar, g.shot_bar);
    return true;
  });

  // replay-screen-start: back to the page, its marks offered, one chosen, the replay started there.
  press(SDL_SCANCODE_ESCAPE);
  select_entry(7);  // Stop the replay (after Resume, Take over here, Restart, Mark start, Settings, Controls, Folder)
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(20));
  S_.push_back([=, this] {
    const std::vector<ReplayMark> want = replay_marks(g.moments);
    std::error_code ec;
    const bool file = std::filesystem::is_regular_file(moments_file(g.replay), ec);
    const bool known = ui_->page() == Page::kReplays && sel_marks_known_ && sel_marks_ == want && !want.empty();
    g.start.add(file, file ? "the moments file written beside the replay" : "NO moments file beside the replay");
    g.start.add(known, known ? "back on the page, its " + std::to_string(want.size()) + " marks offered"
                             : "back on the page its marks are NOT offered");
    // The first boss's or mid-boss's coming, else the last mark.
    int c = static_cast<int>(want.size()) - 1;
    for (int i = static_cast<int>(want.size()) - 1; i >= 0; --i)
      if (want[static_cast<size_t>(i)].kind == MarkKind::kBoss || want[static_cast<size_t>(i)].kind == MarkKind::kMidBoss) c = i;
    g.want = c >= 0 ? static_cast<int64_t>(want[static_cast<size_t>(c)].frame) : -1;
    g.want_name = c >= 0 ? replay_mark_name(want[static_cast<size_t>(c)]) : "";
    g.before = static_cast<size_t>(c + 1);  // Right presses to it
    return true;
  });
  S_.push_back([this] {
    if (ui_->start_choice() >= static_cast<int>(g.before) || st_->stage_frames > 600) return true;
    if (st_->stage_frames % 4 == 0) {
      push_key(window_, SDL_SCANCODE_RIGHT, true);
      push_key(window_, SDL_SCANCODE_RIGHT, false);
    }
    return false;
  });
  S_.push_back(wait(20));
  // The same replay as a casual one (its badge above the note takes room at the column's foot), wide and upright: the
  // marks to start at still drawn under its stage and score, the chosen one named.
  auto casual_start = [&](bool tall) {
    S_.push_back([=, this] {
      if (!replays_.empty()) replays_[0].head.casual = true;
      if (tall) test_canvas_ = {1080, 1920};
      render();
      present();
      return true;
    });
    S_.push_back(wait(3));
    S_.push_back([=, this] {
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const auto boxes = measured(rgb, w, h);
      const std::string file = std::string("replay-screen-start-casual") + (tall ? "-upright" : "") + g.tail + ".png";
      const bool wrote = !rgb.empty() && write_png(st_->out / file, rgb, w, h);
      const std::string where = tall ? "upright" : "wide";
      const bool seen = wrote && drawn(boxes, tr(S::kBadgeCasual)) && drawn(boxes, g.want_name);
      g.start.add(seen, "as a casual replay, " + where + ", " +
                            (seen ? "\"" + g.want_name + "\" still offered to start at (" + file + ")"
                                  : "\"" + g.want_name + "\" NOT drawn to start at, or no casual badge (" + file + ")"));
      const std::vector<std::string> wrong = ink_problems(boxes, w, h);
      g.start.add(wrong.empty(), wrong.empty() ? "its words clear of each other" : "its words: " + wrong.front());
      if (!replays_.empty()) replays_[0].head.casual = false;
      if (tall) test_canvas_ = {1920, 1080};
      render();
      present();
      return true;
    });
    S_.push_back(wait(3));
  };
  casual_start(false);
  casual_start(true);
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const auto boxes = measured(rgb, w, h);
    g.shot_start = "replay-screen-start" + g.tail + ".png";
    const bool wrote = !rgb.empty() && write_png(st_->out / g.shot_start, rgb, w, h);
    const bool chosen = ui_->start_choice() == static_cast<int>(g.before) && drawn(boxes, g.want_name);
    g.start.add(chosen && wrote, chosen ? "Right chose \"" + g.want_name + "\" to start at" : "\"" + g.want_name + "\" NOT chosen");
    const std::vector<std::string> wrong = ink_problems(boxes, w, h);
    g.start.add(wrong.empty(), wrong.empty() ? "its words clear of each other" : "its words: " + wrong.front());
    g.before = st_->jumps.size();
    g.t0 = SDL_GetTicksNS();
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  until_jump();
  S_.push_back([=, this] {
    g.press_frame = 0;
    judge(g.start, "Enter: the replay started at it", true, 0);
    report("replay-screen-start", g.start, g.shot_start);
    Probe::Finding f;
    f.add(g.checked >= 200 && g.wrong == 0, std::to_string(g.checked) + " frames shown checked, " +
                                                (g.wrong == 0 ? "every one the straight playback's"
                                                              : std::to_string(g.wrong) + " NOT (first: " + g.first_wrong + ")"));
    report("replay-screen-frames", f, "");
    // The bullets of the place left, never marked on the first picture of the place jumped to.
    Probe::Finding m;
    size_t left = 0, marked = 0;
    for (const SelfTest::Jump &j : st_->jumps) {
      left += j.left_marks;
      marked += j.marked;
    }
    m.add(settings_.enemy_bullets != EnemyBullets::kOff, "Enemy bullets " + std::string(settings_.enemy_bullets != EnemyBullets::kOff ? "on" : "NOT on"));
    m.add(left > 0, std::to_string(st_->jumps.size()) + " jumps, " + std::to_string(left) + " of them from a place with bullets marked" +
                        (left > 0 ? "" : " (NONE: nothing tried)"));
    m.add(marked == 0, marked == 0 ? "the first picture after each jump marks no bullet of the place left"
                                   : std::to_string(marked) + " first pictures after a jump MARKED bullets");
    report("replay-screen-marks", m, "");
    quit_ = true;
    return true;
  });
}

bool App::seek_in_selftest() const {
  // And board-screen's (phase 108, board_screen_selftest.cpp), which goes about a shared run with the bar.
  return seek_in_test_ ||
         (opt_.selftest_phase >= kReplayScreenPhase && opt_.selftest_phase <= kReplayScreenPinkPhase) ||
         opt_.selftest_phase == 108;
}

namespace {

[[maybe_unused]] const bool kSteps_ = selftest_steps(
    [](int p) { return p >= kReplayScreenPhase && p <= kReplayScreenPinkPhase; }, &App::group_steps<ReplayScreenSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("replay-screen", 450, [](SelftestRun &r) {
  replay_screen_run(r, kReplayScreenPhase);
});
[[maybe_unused]] const bool kBlkGroup = selftest_group("replay-screen-blk", 460, [](SelftestRun &r) {
  replay_screen_run(r, kReplayScreenBlkPhase);
});
[[maybe_unused]] const bool kPinkGroup = selftest_group("replay-screen-pink", 470, [](SelftestRun &r) {
  replay_screen_run(r, kReplayScreenPinkPhase);
});

}  // namespace

}  // namespace rg
