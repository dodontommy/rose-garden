// The gadgets' own screen's self-test (the group `gadget-screen`, step `gadget-screen`), on made-up screens
// (displays.h, MadeUpScreens): the game's window stays hidden and is only asked for, and the gadgets' window is never
// made; their dashboard is drawn on the main renderer at the made-up screen's size and read back (gadget_screen.h).
// A start of each game (Black Label's and Pink Sweets' where ROSEGARDEN_SELFTEST_ROMS holds their sets), two screens,
// the game on the left one:
//   - (Ibara) the Gadgets page: the Gadget screen row last, "With the game", in English and Japanese, every line
//     measured; Right on it puts the gadgets on the other screen at once: no question, the game's window not asked
//     to move, settings.toml holding the choice; the page's picture is then that screen.
//   - the menu's picture there: the game's art and logo, no word drawn; drawn once, not again while nothing changes.
//   - a credit: the dashboard drawn at most once a board frame in play, not at all paused; paused with a boss up
//     (BossWatch::show_for_test) and a score pace, the dashboard at 1920 x 1080 and at 1080 x 1920 holds every gadget
//     switched on, larger than beside the game, inside the screen, none over another, its words inside their panels,
//     and each panel's words the same as the gadgets beside the game write for the same moment; the game's screen has
//     no gadget then. English and Japanese.
//   - the gadgets' screen pulled out: they are back beside the game with the same words, a note says so, the choice
//     kept. (Ibara) Plugged in again they go back to it; the game moved onto it means With the game.
//   - (Ibara) the loop's frame times measured with and without the dashboard, drawn into a real window kept hidden, in
//     turns by turns and judged by the middle pair; where the plain game cannot keep the board's pace (a computer too
//     busy), measured again, then judged by the dashboard's drawing's time on the processor.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <numeric>
#include <set>

#include "app.h"
#include "ink_log.h"
#include "png.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using selftest::push_key;

constexpr int kDashIbaraPhase = 73, kDashBlkPhase = 74, kDashPinkPhase = 75;
constexpr SDL_DisplayID kMain = 201, kSide = 202;
constexpr int kSettle = 48;

struct Check {
  std::string what;
  bool ok = false;
  std::string detail;
};

// Frame times measured in one case: the time between two board frames, and the dashboard's own drawing.
// (The drawing's time on the processor too: the loop's thread's, which a busy computer changes little.)
struct Times {
  std::vector<double> frame_ms, draw_ms, draw_cpu_ms;
};

// One case being measured, a turn at a time: what it is, and where its sampling stands.
struct TimedCase {
  std::string name;
  bool dash = false, vsync = false;
  bool begun = false;
  uint64_t last_ns = 0, last_frame = 0, drawn = 0, first_loop = 0;
  int skip = 0;                 // frames left out after the switch (a window opened or closed)
  std::vector<double> turn_ms;  // this turn's frame times
};

// The two cases compared (the dashboard off and on, without vsync), in short turns by turns, so a computer busy for a
// while weighs on both alike; judged by the middle of the pairs. A set of them measured again while the plain game
// alone did not keep the board's pace (the computer too busy to tell anything by the clock).
struct TimedTurns {
  TimedCase cases[2];
  int index = 0, set = 0;
  std::vector<double> off, on;  // this set's turns: the mean frame (ms) without the dashboard, then with it
  std::string sets;             // the sets before, as text
};

double middle_of(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[(v.size() - 1) / 2];
}

struct DashProbe {
  MadeUpScreens screens;
  std::vector<Check> checks;
  std::set<int> ran;
  std::vector<std::string> shots;
  std::map<std::string, Times> times;
  std::vector<std::string> time_order;
  void check(const std::string &what, bool ok, const std::string &detail) { checks.push_back({what, ok, detail}); }
};
DashProbe g_dash;

ScreenInfo made_up(SDL_DisplayID id, const char *name, int x, int y, int w, int h, float hz, bool primary) {
  ScreenInfo s;
  s.id = id;
  s.name = name;
  s.bounds = {x, y, w, h};
  s.usable = {x, y, w, h - 48};
  s.mode_w = w;
  s.mode_h = h;
  s.refresh = hz;
  s.primary = primary;
  return s;
}
std::vector<ScreenInfo> two_screens() {
  return {made_up(kSide, "ROSE SIDE", 1920, 0, 1920, 1080, 144, false),
          made_up(kMain, "ROSE MAIN", 0, 0, 1920, 1080, 60, true)};
}

void push_display(Uint32 type, SDL_DisplayID id) {
  SDL_Event e{};
  e.type = type;
  e.display.timestamp = SDL_GetTicksNS();
  e.display.displayID = id;
  SDL_PushEvent(&e);
}

const char *game_of(int phase) {
  return phase == kDashBlkPhase ? "ibarablk" : phase == kDashPinkPhase ? "pinkswts" : "ibara";
}

// Each gadget's words, by panel.
using Words = std::map<std::string, std::multiset<std::string>>;
Words gadget_words(const std::vector<InkBox> &boxes) {
  Words w;
  for (const InkBox &b : boxes)
    if (b.region.size() > 7 && b.region.compare(b.region.size() - 7, 7, " gadget") == 0) w[b.region].insert(b.text);
  return w;
}
size_t word_count(const Words &w) {
  size_t n = 0;
  for (const auto &[k, v] : w) n += v.size();
  return n;
}
// Where two sets of panels' words differ, or empty.
std::string words_differ(const Words &beside, const Words &dash) {
  for (const auto &[region, words] : beside) {
    const auto it = dash.find(region);
    if (it == dash.end()) return region + " NOT on the dashboard";
    if (it->second != words) {
      std::string a, b;
      for (const std::string &s : words) a += (a.empty() ? "" : " ") + s;
      for (const std::string &s : it->second) b += (b.empty() ? "" : " ") + s;
      return region + ": beside \"" + a.substr(0, 120) + "\", on its screen \"" + b.substr(0, 120) + "\"";
    }
  }
  return {};
}

std::string num(double v, int places = 1) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  return b;
}

std::string summary(const std::vector<double> &v) {
  if (v.empty()) return "none";
  std::vector<double> s = v;
  std::sort(s.begin(), s.end());
  const double mean = std::accumulate(s.begin(), s.end(), 0.0) / static_cast<double>(s.size());
  const double p99 = s[std::min(s.size() - 1, static_cast<size_t>(static_cast<double>(s.size()) * 0.99))];
  return "mean " + num(mean, 2) + " ms, 99% under " + num(p99, 2) + " ms, most " + num(s.back(), 2) + " ms (" +
         std::to_string(s.size()) + ")";
}

}  // namespace

static void gadget_screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  SelftestLog::Step step{"gadget-screen", false, "", ""};
  if (!options.game) {
    step.note = "no ROM set given";
    log.steps.push_back(step);
    return;
  }
  g_dash = DashProbe{};
  std::string skipped;
  for (const int phase : {kDashIbaraPhase, kDashBlkPhase, kDashPinkPhase}) {
    const char *id = game_of(phase);
    std::error_code ec;
    Options o = options;
    std::filesystem::path art_from = first;
    if (phase != kDashIbaraPhase) {
      const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
      const std::filesystem::path zip = roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip")
                                                      : std::filesystem::path();
      if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
        skipped += std::string(skipped.empty() ? "" : "; ") + id + " skipped: " +
                   (zip.empty() ? "ROSEGARDEN_SELFTEST_ROMS is not set" : "no " + path_to_utf8(zip.filename()));
        continue;
      }
      o.game.reset();
      o.play = id;
      o.roms = {{id, zip}};
      art_from = options.data / (phase == kDashBlkPhase ? "selftest-blk" : "selftest-pink");
    }
    const std::filesystem::path d = options.data / (std::string("selftest-gadget-screen-") + id);
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(art_from, id) / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
    Settings s;
    s.first_run_done = true;
    save_settings(d, s);
    g_dash.screens.set = two_screens();
    o.selftest_phase = phase;
    o.log = &log;
    o.data = d;
    o.screens = &g_dash.screens;
    {
      App app(std::move(o));
      app.run();
    }
    if (!g_dash.ran.count(phase)) g_dash.check(std::string(id) + "'s start", false, "it did NOT reach its end");
  }
  // One sheet of the pictures: each a quarter of 1920 x 1080 wide (an upright one stands in its own height).
  bool ok = g_dash.ran.count(kDashIbaraPhase) > 0;
  std::string note;
  for (const Check &c : g_dash.checks) {
    ok = ok && c.ok;
    note += (note.empty() ? "" : "; ") + std::string(c.ok ? "" : "FAILED ") + c.what + ": " + c.detail;
  }
  if (!g_dash.time_order.empty()) {
    note += "; FRAME TIMES (board frame to board frame, at the board's rate; the dashboard's own drawing): ";
    for (const std::string &k : g_dash.time_order) {
      const Times &t = g_dash.times[k];
      note += k + ": frames " + summary(t.frame_ms) +
              (t.draw_ms.empty() ? "" : ", drawing it " + summary(t.draw_ms) + ", of the processor " + summary(t.draw_cpu_ms)) +
              "; ";
    }
  }
  if (!skipped.empty()) note += "; " + skipped;
  step.ok = ok;
  step.note = note;
  if (!g_dash.shots.empty()) step.shot = g_dash.shots.front();
  log.steps.push_back(step);
}

void App::add_gadget_screen_steps() {
  auto &S_ = st_->script;
  DashProbe &P = g_dash;
  const int phase = opt_.selftest_phase;
  const bool ibara = phase == kDashIbaraPhase;
  const std::string id = game_of(phase);
  const std::string pre = "gadget-screen-" + id + "-";
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto run = [&](std::function<void()> f) {
    S_.push_back([f] {
      f();
      return true;
    });
  };
  auto side_choice = [this] {
    for (const ScreenInfo &s : screens_)
      if (s.id == kSide) return choice_of(s, screens_);
    return ScreenChoice{};
  };
  auto on_disk = [this] {
    std::string w;
    return load_settings(opt_.data, w).gadget_screen;
  };
  // A texture of the main renderer read back as RGB.
  auto read_tex = [this](SDL_Texture *t, std::vector<uint8_t> &rgb, int &w, int &h) {
    if (!t) return false;
    SDL_SetRenderTarget(renderer_, t);
    SDL_Surface *got = SDL_RenderReadPixels(renderer_, nullptr);
    SDL_SetRenderTarget(renderer_, nullptr);
    if (!got) return false;
    SDL_Surface *conv = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGB24);
    SDL_DestroySurface(got);
    if (!conv) return false;
    w = conv->w;
    h = conv->h;
    rgb.resize(static_cast<size_t>(w) * h * 3);
    for (int y = 0; y < h; ++y)
      std::copy_n(static_cast<const uint8_t *>(conv->pixels) + static_cast<size_t>(y) * conv->pitch,
                  static_cast<size_t>(w) * 3, rgb.data() + static_cast<size_t>(y) * w * 3);
    SDL_DestroySurface(conv);
    return true;
  };
  auto save = [this, &P](const std::vector<uint8_t> &rgb, int w, int h, const std::string &file) {
    const bool ok = !rgb.empty() && write_png(st_->out / file, rgb, w, h);
    if (ok) P.shots.push_back(file);
    return ok;
  };
  // The game's screen drawn with its words measured, read back: as play shows it (paused, the pause menu stands over
  // it; here the stopped game's screen itself is drawn, as it is when play goes on).
  auto measure_game = [this](std::vector<uint8_t> &rgb, int &w, int &h) {
    InkLog &ink = ink_log();
    ink.boxes.clear();
    ink.regions.clear();
    ink.on = true;
    const Mode keep = mode_;
    mode_ = Mode::kGame;
    render();
    mode_ = keep;
    ink.on = false;
    std::vector<InkBox> boxes = std::move(ink.boxes);
    ink.boxes.clear();
    if (!read_canvas(rgb, w, h)) rgb.clear();
    present();
    return boxes;
  };
  // The gadgets' screen drawn as update_gadget_screen draws it, its words measured, read back.
  auto measure_dash = [this, read_tex](std::vector<uint8_t> &rgb, int &w, int &h) {
    std::vector<InkBox> boxes;
    const SDL_Point size = gadget_screen_size();
    gadget_dirty_ = true;
    update_gadget_screen();
    if (!gadget_tex_ || size.x <= 0) {
      rgb.clear();
      return boxes;
    }
    InkLog &ink = ink_log();
    ink.boxes.clear();
    ink.regions.clear();
    ink.on = true;
    SDL_SetRenderTarget(renderer_, gadget_tex_);
    draw_gadget_screen(renderer_, text_, art_, size.x, size.y);
    SDL_SetRenderTarget(renderer_, nullptr);
    ink.on = false;
    boxes = std::move(ink.boxes);
    ink.boxes.clear();
    if (!read_tex(gadget_tex_, rgb, w, h)) rgb.clear();
    return boxes;
  };
  auto settings_page = [&](S label_want) {
    run([this] {
      ui_->open(Page::kSettings);
      ui_->set_tab(5);
      ui_->set_more(true);
    });
    S_.push_back(wait(kSettle));
    S_.push_back([this, label_want] {
      // The row is the last behind More.
      const int want = ui_->entries(Page::kSettings) - 1;
      const int at = ui_->selection(Page::kSettings);
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      (void)label_want;
      return st_->stage_frames > 200;
    });
    S_.push_back(wait(kSettle));
  };
  // The page drawn, its words measured: whole, inside their panels, and `want` among them.
  auto page_picture = [this, &P, save](const std::string &file, std::function<std::string()> wanted) {
    return [this, &P, save, file, wanted] {
      const std::string want = wanted();
      InkLog &ink = ink_log();
      ink.boxes.clear();
      ink.regions.clear();
      ink.on = true;
      render();
      ink.on = false;
      const std::vector<InkBox> boxes = ink.boxes;
      ink.boxes.clear();
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const bool read = read_canvas(rgb, w, h);
      present();
      const bool wrote = read && save(rgb, w, h, file);
      bool found = false;
      for (const InkBox &b : boxes) found = found || b.text.find(want) != std::string::npos;
      const std::vector<std::string> trouble = selftest::ink_problems(boxes, w, h);
      P.check(file, wrote && found && trouble.empty(),
              std::string(found ? "shows \"" : "does NOT show \"") + want + "\"" +
                  (trouble.empty() ? ", every line whole and clear of the others" : ", " + trouble.front()));
      return true;
    };
  };

  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  run([this, &P, phase] {
    P.ran.insert(phase);
    // The game on the left-hand screen, kept there; the gadgets beside it.
    settings_.screen = ScreenChoice{false, "ROSE MAIN", 1920, 1080, 0, 0, 0};
    apply_window("choice");
    keep_screen(true);
  });
  S_.push_back(wait(4));

  auto asks = std::make_shared<size_t>(0);
  if (ibara) {
    // The Gadgets page: the row last, With the game; Right puts them on the other screen at once.
    settings_page(S::kGadgetScreen);
    run([this, &P] {
      const std::string v = ui_->row_value(S::kGadgetScreen);
      P.check("row", ui_->gadget_screen_row() && v == tr(S::kGadgetScreenWithGame) && gadget_on_ == 0,
              "the Gadgets page's last row says \"" + v + "\" with " + std::to_string(screens_.size()) + " screens");
    });
    S_.push_back(page_picture(pre + "row-en.png", [] { return std::string(tr(S::kGadgetScreen)); }));
    run([] { set_language("ja"); });
    S_.push_back(wait(2));
    S_.push_back(page_picture(pre + "row-ja.png", [] { return std::string(tr(S::kGadgetScreenWithGame)); }));
    run([] { set_language("en"); });
    S_.push_back(wait(2));
    run([this, asks] { *asks = window_asks_.size(); });
    S_.push_back(key(SDL_SCANCODE_RIGHT));
    S_.push_back(wait(3));
    run([this, &P, asks, on_disk] {
      const ScreenChoice disk = on_disk();
      const bool moved = gadget_on_ == kSide && gadgets_.away();
      const bool no_question = !ui_->asking_screen() && window_asks_.size() == *asks;
      const std::string v = ui_->row_value(S::kGadgetScreen);
      P.check("chosen", moved && no_question && !disk.automatic && disk.name == "ROSE SIDE" && v == "2: ROSE SIDE, 1920 x 1080",
              std::string(moved ? "on screen 2 at once" : "NOT on screen 2") + "; " +
                  (no_question ? "no question, the game's window not asked to move" : "a question or a move of the game") +
                  "; settings.toml " + (disk.automatic ? "does NOT hold it" : "holds " + disk.name) + "; the row says \"" + v +
                  "\"");
      // Right again: round past the game's own screen to With the game.
    });
    S_.push_back(wait(kSettle));
    S_.push_back(page_picture(pre + "page-en.png", [] { return std::string("ROSE SIDE"); }));
    run([] { set_language("ja"); });
    S_.push_back(wait(2));
    S_.push_back(page_picture(pre + "page-ja.png", [] { return std::string("ROSE SIDE"); }));
    run([] { set_language("en"); });
    S_.push_back(wait(2));
    S_.push_back(key(SDL_SCANCODE_RIGHT));
    S_.push_back(wait(3));
    run([this, &P] {
      P.check("round to With the game", settings_.gadget_screen.automatic && gadget_on_ == 0,
              "Right from screen 2 gives \"" + ui_->row_value(S::kGadgetScreen) + "\" (the game's own screen left out)");
    });
    S_.push_back(key(SDL_SCANCODE_RIGHT));
    S_.push_back(wait(3));
  } else {
    run([this, side_choice] {
      settings_.gadget_screen = side_choice();
      save_settings_now();
      apply_settings(false);
    });
    S_.push_back(wait(3));
  }

  // The menu's picture: the art and the logo, no word; drawn once and not again while nothing changes. A redraw in the
  // first 40 loops must say what changed (an event from outside, the real screens', can come at any time): what it
  // shows (its key), or a change outside it; then 40 more loops without one.
  auto draws = std::make_shared<uint64_t>(0);
  auto frame0 = std::make_shared<uint64_t>(0);
  auto key0 = std::make_shared<std::string>();
  auto first = std::make_shared<uint64_t>(0);
  auto why = std::make_shared<std::string>();
  // The system's events that have it drawn again (its own window shown or uncovered, a screen's change: a busy
  // computer's window server sends them at any time), in each stretch: a redraw they explain is not counted against it.
  auto outside0 = std::make_shared<uint64_t>(0);
  auto first_outside = std::make_shared<uint64_t>(0);
  run([this] { ui_->open(Page::kTitle); });
  S_.push_back(wait(kSettle));
  run([this, draws, key0, outside0] {
    *draws = gadget_draws_;
    *key0 = gadget_key_;
    *outside0 = st_->gadget_outside;
  });
  S_.push_back(wait(40));
  run([this, draws, key0, first, why, outside0, first_outside] {
    *first = gadget_draws_ - *draws;
    *first_outside = st_->gadget_outside - *outside0;
    if (*first) {
      *why = gadget_key_ == *key0 ? "nothing it shows changed (a change outside it: an event, a setting)"
                                  : "what it shows changed, from \"" + *key0 + "\" to \"" + gadget_key_ + "\"";
      *key0 = gadget_key_;
    }
    *draws = gadget_draws_;
    *outside0 = st_->gadget_outside;
  });
  S_.push_back(wait(40));
  run([this, &P, draws, first, why, measure_dash, save, pre, outside0, first_outside] {
    const uint64_t more = gadget_draws_ - *draws;
    const uint64_t outside = st_->gadget_outside - *outside0;
    // What no event of the system's explains: at most one redraw an event.
    const uint64_t first_own = *first - std::min(*first, *first_outside);
    const uint64_t more_own = more - std::min(more, outside);
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measure_dash(rgb, w, h);
    // Not flat: the art is there (its luminance spread over the screen), or plain night before it.
    double sum = 0, sq = 0;
    size_t n = 0;
    for (size_t i = 0; i + 2 < rgb.size(); i += 3 * 97) {
      const double l = 0.3 * rgb[i] + 0.59 * rgb[i + 1] + 0.11 * rgb[i + 2];
      sum += l;
      sq += l * l;
      ++n;
    }
    const double sd = n ? std::sqrt(std::max(0.0, sq / n - (sum / n) * (sum / n))) : 0;
    const bool wrote = save(rgb, w, h, pre + "menu.png");
    P.check(std::string(game_id()) + " menu picture",
            gadget_on_ == kSide && gadget_scene() == DashScene::kMenu && boxes.empty() && art_set_ && sd > 6 &&
                first_own <= 1 && more_own == 0 && wrote && w == 1920 && h == 1080,
            std::to_string(w) + " x " + std::to_string(h) + ", " + std::to_string(boxes.size()) +
                " words, the art's light spread " + num(sd) + ", drawn " + std::to_string(more) +
                " more times in 40 loops with nothing changing" +
                (outside ? " (" + std::to_string(outside) + " events of the system's: its window's or a screen's, " +
                               std::to_string(more_own) + " redraws not explained by them)"
                         : "") +
                (*first ? " (in the 40 before, " + std::to_string(*first) + " times: " + *why + "; " +
                              std::to_string(*first_outside) + " events of the system's)"
                        : ""));
  });

  // A credit: drawn at most once a board frame in play.
  run([this] { ui_->set_selection(Page::kTitle, 0); });
  S_.push_back(wait(3));
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 200; });
  run([this, frame0] { *frame0 = machine_ ? machine_->frame() + 1 : 0; });
  auto in_play = std::make_shared<std::pair<uint64_t, uint64_t>>(0, 0);
  auto draws_end = std::make_shared<uint64_t>(0);
  S_.push_back([this, frame0, draws, in_play, draws_end] {
    if (mode_ != Mode::kGame || !machine_) return true;
    const uint64_t since = machine_->frame() + 1 - *frame0;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      input_.press(button, long_play_held(button, since));
    }
    if (since == 700) {
      *draws = gadget_draws_;
      in_play->first = machine_->frame();
    }
    if (since >= 820) {
      in_play->second = machine_->frame();
      *draws_end = gadget_draws_;
      return true;
    }
    return false;
  });
  run([this, &P, draws, in_play, draws_end] {
    input_.release_forced();
    const uint64_t frames = in_play->second - in_play->first, more = *draws_end - *draws;
    P.check(std::string(game_id()) + " in play", frames > 60 && more <= frames && more * 2 >= frames && gadgets_.away() &&
                                                       !gadgets_.last_plan().shown(),
            "drawn " + std::to_string(more) + " times in " + std::to_string(frames) + " board frames" +
                (gadgets_.play().in_play ? ", player 1 in play" : ", player 1 not (yet) in play") +
                "; none beside the game");
  });
  // Paused: not drawn again. The speed gadget's pace turns to "--.--" a quarter second after the last board frame, by
  // the clock (gadgets.cpp), and that one change is drawn: the count starts once it has passed, and 30 loops on (under
  // the self-test a loop that draws does not rest, so 30 loops can pass inside the quarter second on a busy computer).
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back([this] { return (mode_ == Mode::kMenu && ui_->page() == Page::kPause) || st_->stage_frames > 60; });
  auto pause_seen = std::make_shared<uint64_t>(0);
  run([pause_seen] { *pause_seen = SDL_GetTicksNS(); });
  S_.push_back(wait(30));
  S_.push_back([pause_seen] { return SDL_GetTicksNS() - *pause_seen >= 400'000'000ull; });
  // (A redraw the system's events explain, a screen's change or its window's, as the menu's count above: not counted.)
  auto paused_outside = std::make_shared<uint64_t>(0);
  auto paused_key = std::make_shared<std::string>();
  run([this, draws, frame0, paused_outside, paused_key] {
    *draws = gadget_draws_;
    *frame0 = machine_ ? machine_->frame() : 0;
    *paused_outside = st_->gadget_outside;
    *paused_key = gadget_key_;
  });
  S_.push_back(wait(30));
  run([this, &P, draws, frame0, paused_outside, paused_key] {
    const uint64_t frame = machine_ ? machine_->frame() : 0;
    const uint64_t more = gadget_draws_ - *draws, outside = st_->gadget_outside - *paused_outside;
    const uint64_t own = more - std::min(more, outside);
    P.check(std::string(game_id()) + " paused", own == 0 && gadget_scene() == DashScene::kGadgets,
            "drawn " + std::to_string(more) + " times in 30 loops paused (the board ran " +
                std::to_string(frame - *frame0) + " frames meanwhile" +
                (outside ? "; " + std::to_string(outside) + " of the system's events to draw it again" : std::string()) +
                (own == 0             ? std::string()
                 : gadget_key_ == *paused_key ? "; nothing it shows changed"
                                              : "; what it shows changed, from \"" + *paused_key + "\" to \"" + gadget_key_ + "\"") +
                ")");
    // A boss up and a score pace, as the gadgets would show them.
    std::vector<BossWatch::Part> parts;
    for (int i = 0; i < 3; ++i) parts.push_back({i, 1, 0x2d, 10000, 40 - 9 * i, 40});
    gadgets_.boss().show_for_test(BossWatch::State::kHere, {20, 1, 0x2d, 100000, 312, 500}, parts, 47 * 60 + 12);
    gadgets_.pace().show_for_test(-123450, 2345670);
  });
  // The speed gadget's pace goes to "--.--" a quarter second after the last board frame, by the clock: wait for it,
  // so that both drawings compared below (beside the game, then on its screen) read the pause as it stands.
  auto paused_at = std::make_shared<uint64_t>(0);
  run([paused_at] { *paused_at = SDL_GetTicksNS(); });
  S_.push_back([this, paused_at] {
    const uint64_t now = SDL_GetTicksNS();
    return gadgets_.speed().pace(now) < 0 || now - *paused_at > 5'000'000'000ull;
  });
  // The dashboard against the gadgets beside the game, wide, upright, in English and Japanese.
  auto beside = std::make_shared<Words>();
  auto compare = [&, beside](const std::string &tag, bool upright) {
    run([this, &P, beside, side_choice, measure_game, measure_dash, save, pre, tag, upright] {
      // Beside the game, With the game.
      settings_.gadget_screen = ScreenChoice{};
      update_gadget_screen();
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      *beside = gadget_words(measure_game(rgb, w, h));
      // On their own screen.
      settings_.gadget_screen = side_choice();
      update_gadget_screen();
      const std::vector<InkBox> game_boxes = measure_game(rgb, w, h);
      const bool game_clear = gadget_words(game_boxes).empty() && !gadgets_.last_plan().shown();
      if (tag == "en" && !upright) save(rgb, w, h, pre + "game.png");
      const std::vector<InkBox> boxes = measure_dash(rgb, w, h);
      const Words dash = gadget_words(boxes);
      const GadgetPlan plan = gadgets_.dashboard_plan(settings_, w, h);
      int placed = 0, outside = 0, over = 0;
      const auto all = plan.boxes();
      for (size_t i = 0; i < all.size(); ++i) {
        const SDL_FRect &b = all[i];
        if (b.w <= 0) continue;
        ++placed;
        outside += b.x < 0 || b.y < 0 || b.x + b.w > static_cast<float>(w) || b.y + b.h > static_cast<float>(h);
        for (size_t j = i + 1; j < all.size(); ++j) {
          SDL_FRect both{};
          over += all[j].w > 0 && SDL_GetRectIntersectionFloat(&b, &all[j], &both) && both.w > 0.5f && both.h > 0.5f;
        }
      }
      // Every gadget switched on that the game has.
      int wanted = (settings_.gadget_speed ? 1 : 0) + (settings_.gadget_inputs ? 1 : 0);
      const uint32_t has = gadget_set(game_id());
      const std::pair<uint32_t, GadgetPlace> plays[] = {
          {kRankGadget, settings_.gadget_rank},   {kPowerGadget, settings_.gadget_power}, {kMedalGadget, settings_.gadget_medal},
          {kLivesGadget, settings_.gadget_lives}, {kItemsGadget, settings_.gadget_items}, {kBombsGadget, settings_.gadget_bombs},
          {kShieldGadget, settings_.gadget_shield}, {kBossGadget, settings_.gadget_boss}, {kPaceGadget, settings_.gadget_pace}};
      for (const auto &[g, place] : plays) wanted += (has & g) && place != GadgetPlace::kOff;
      const std::vector<std::string> trouble = selftest::ink_problems(boxes, w, h);
      const std::string differ = words_differ(*beside, dash);
      const bool boss = dash.count("the boss gadget") > 0;
      const bool size_ok = upright ? (w == 1080 && h == 1920) : (w == 1920 && h == 1080);
      const std::string file = pre + (upright ? "upright-" : "wide-") + tag + ".png";
      const bool wrote = save(rgb, w, h, file);
      P.check(std::string(game_id()) + (upright ? " upright " : " wide ") + tag,
              size_ok && wrote && game_clear && placed == wanted && outside == 0 && over == 0 && plan.u > 1.0f &&
                  trouble.empty() && differ.empty() && boss && word_count(*beside) >= 10,
              std::to_string(w) + " x " + std::to_string(h) + ": " + std::to_string(placed) + " of " + std::to_string(wanted) +
                  " gadgets in " + std::to_string(plan.columns) + " columns at " + num(plan.u, 2) + " times their size beside a " +
                  "1080-line game (beside: 1.00), " + std::to_string(outside) + " outside the screen, " + std::to_string(over) +
                  " over another; " + std::to_string(word_count(dash)) + " words" +
                  (trouble.empty() ? ", each whole inside its panel" : ", " + trouble.front()) +
                  (differ.empty() ? ", each panel's the same as beside the game (" + std::to_string(word_count(*beside)) + ")"
                                  : "; NOT the same: " + differ) +
                  (boss ? ", the boss up" : ", NO boss panel") +
                  (game_clear ? "; the game's screen without gadgets" : "; gadgets STILL on the game's screen"));
    });
  };
  compare("en", false);
  run([] { set_language("ja"); });
  S_.push_back(wait(2));
  compare("ja", false);
  run([] { set_language("en"); });
  // Upright: the gadgets' screen turned to 1080 x 1920.
  run([&P] {
    for (ScreenInfo &s : P.screens.set)
      if (s.id == kSide) {
        s.bounds = {1920, 0, 1080, 1920};
        s.usable = {1920, 0, 1080, 1920 - 48};
        s.mode_w = 1080;
        s.mode_h = 1920;
      }
    push_display(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED, kSide);
  });
  S_.push_back(wait(4));
  compare("en", true);
  run([] { set_language("ja"); });
  S_.push_back(wait(2));
  compare("ja", true);
  run([] { set_language("en"); });
  S_.push_back(wait(2));

  // The gadgets' screen pulled out: back beside the game, the same words, a note; the choice kept.
  run([&P] {
    P.screens.set.erase(std::remove_if(P.screens.set.begin(), P.screens.set.end(), [](const ScreenInfo &s) { return s.id == kSide; }),
                        P.screens.set.end());
    push_display(SDL_EVENT_DISPLAY_REMOVED, kSide);
  });
  S_.push_back(wait(6));
  run([this, &P, beside, measure_game, save, on_disk, pre] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const Words back = gadget_words(measure_game(rgb, w, h));
    const bool wrote = save(rgb, w, h, pre + "back.png");
    const ScreenChoice disk = on_disk();
    const std::string differ = words_differ(*beside, back);
    P.check(std::string(game_id()) + " screen gone",
            gadget_on_ == 0 && !gadgets_.away() && gadgets_.last_plan().shown() && differ.empty() &&
                note_ == tr(S::kGadgetScreenGone) && !disk.automatic && disk.name == "ROSE SIDE" && wrote,
            std::string(gadget_on_ ? "STILL on their screen" : "back beside the game") + ", " +
                (differ.empty() ? "the same words as before (" + std::to_string(word_count(back)) + ")" : "NOT the same: " + differ) +
                "; the note says \"" + note_ + "\"; settings.toml " +
                (disk.automatic ? "LOST the choice" : "keeps " + disk.name));
  });

  if (ibara) {
    // Plugged in again: back on it. Then the game moved onto it: that is With the game.
    run([&P] {
      P.screens.set = two_screens();
      push_display(SDL_EVENT_DISPLAY_ADDED, kSide);
    });
    S_.push_back(wait(6));
    run([this, &P, side_choice] {
      // The game moved onto it but the move not kept: the gadgets' choice stands, and they go back to their screen.
      settings_.screen = side_choice();
      apply_window("choice");
      const bool asked = keep_.on;
      update_gadget_screen();
      const bool asking_kept = !settings_.gadget_screen.automatic && settings_.gadget_screen.name == "ROSE SIDE";
      const bool asking_beside = gadget_on_ == 0 && !gadgets_.away();
      keep_screen(false);
      update_gadget_screen();
      const bool back = !settings_.gadget_screen.automatic && settings_.gadget_screen.name == "ROSE SIDE" &&
                        gadget_on_ == kSide && gadgets_.away() && window_display() == kMain;
      P.check("the game moved onto it, not kept", asked && asking_kept && asking_beside && back,
              std::string(asked ? "asked" : "NOT asked") + "; while asked the choice " +
                  (asking_kept ? "stands" : "was LOST") + " and the gadgets are " +
                  (asking_beside ? "beside the game" : "NOT beside the game") + "; not kept: " +
                  (back ? "the game on screen 1, the gadgets back on screen 2"
                        : "NOT back (choice " + (settings_.gadget_screen.automatic ? std::string("With the game")
                                                                                   : settings_.gadget_screen.name) +
                              ", on " + std::to_string(gadget_on_) + ")"));
    });
    run([this, &P, side_choice] {
      const bool again = gadget_on_ == kSide;
      settings_.screen = side_choice();
      apply_window("choice");
      keep_screen(true);
      update_gadget_screen();
      P.check("plugged in, then the game moved onto it",
              again && settings_.gadget_screen.automatic && gadget_on_ == 0 && !gadgets_.away(),
              std::string(again ? "back on screen 2 once it came back" : "NOT back on screen 2") + "; the game moved there: " +
                  (settings_.gadget_screen.automatic ? "With the game" : "STILL " + settings_.gadget_screen.name));
      settings_.screen = ScreenChoice{false, "ROSE MAIN", 1920, 1080, 0, 0, 0};
      apply_window("choice");
      keep_screen(true);
    });

    // The loop's frame times, at the board's own rate, with the dashboard off and on: drawn into a real window kept
    // hidden (a self-test never shows one), the game's renderer without and with vertical sync.
    S_.push_back(wait(4));
    run([this] { ui_->actions.push_back(Action::kResume); });
    S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 60; });
    // A turn of a case begun: the dashboard on or off, vsync on or off; its first frames left out (the window just opened
    // or closed, the renderer's vsync just changed).
    auto begin_case = [this, &P, side_choice](TimedCase &c) {
      real_timing_ = true;
      last_tick_ns_ = SDL_GetTicksNS();
      gadget_measure_ = true;
      SDL_SetRenderVSync(renderer_, c.vsync ? 1 : 0);
      settings_.gadget_screen = c.dash ? side_choice() : ScreenChoice{};
      update_gadget_screen();
      if (std::find(P.time_order.begin(), P.time_order.end(), c.name) == P.time_order.end()) P.time_order.push_back(c.name);
      c.begun = true;
      c.last_ns = 0;
      c.last_frame = 0;
      c.skip = 10;
      c.turn_ms.clear();
      c.drawn = gadget_draws_;
      c.first_loop = st_->stage_frames;
    };
    // A loop of it sampled: the time from one board frame to the next, and the dashboard's drawing (its time, and its
    // thread's time on the processor). True once `want` frames are measured (or, against never, 20000 loops went by).
    auto sample = [this, &P](TimedCase &c, size_t want) {
      const uint64_t now = SDL_GetTicksNS(), frame = machine_ ? machine_->frame() : 0;
      Times &t = P.times[c.name];
      const bool next = frame != c.last_frame;
      if (c.last_ns && next) {
        if (c.skip > 0) {
          --c.skip;
        } else {
          const double ms = static_cast<double>(now - c.last_ns) / 1e6;
          c.turn_ms.push_back(ms);
          t.frame_ms.push_back(ms);
        }
      }
      if (next || !c.last_ns) {
        c.last_ns = now;
        c.last_frame = frame;
      }
      if (gadget_draws_ != c.drawn) {
        if (c.skip == 0) {
          t.draw_ms.push_back(static_cast<double>(gadget_draw_ns_) / 1e6);
          t.draw_cpu_ms.push_back(static_cast<double>(gadget_draw_cpu_ns_) / 1e6);
        }
        c.drawn = gadget_draws_;
      }
      return c.turn_ms.size() >= want || st_->stage_frames - c.first_loop > 20000;
    };
    auto mean = [](const std::vector<double> &v) {
      return v.empty() ? 0.0 : std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    };
    static constexpr size_t kTurnFrames = 60;  // board frames a turn measures, a second
    static constexpr size_t kPairs = 7;        // turns without and with the dashboard, a set
    static constexpr int kSets = 3;            // sets at most, while the plain game does not keep the board's pace
    static constexpr double kPeriodMs = 1000.0 / kFrameRate;
    static constexpr double kKeptMs = kPeriodMs + 1.0;  // the plain game keeps the board's pace: its middle turn this or less
    static constexpr double kMostMs = 1.0;     // the dashboard may cost the board's frames this much, in the middle pair
    // Its drawing, the loop's time on the processor a board frame, at most: a quarter of the frame, which leaves the
    // board its own (about 1 ms here, on the Mac).
    static constexpr double kMostCpuMs = kPeriodMs / 4;
    auto turns = std::make_shared<TimedTurns>();
    turns->cases[0].name = "game screen without vsync, no dashboard";
    turns->cases[1].name = "game screen without vsync, dashboard on its own (144 Hz, made up) screen";
    turns->cases[1].dash = true;
    // The two compared, a turn without, a turn with, kPairs times; a set again while the plain game alone did not keep
    // the board's pace (a cost of the dashboard's cannot slow the turns without it).
    S_.push_back([this, &P, turns, begin_case, sample, mean] {
      TimedTurns &f = *turns;
      TimedCase &c = f.cases[f.index];
      if (!c.begun) {
        if (f.index == 0 && f.off.empty()) {
          ++f.set;
          for (const TimedCase &k : f.cases) P.times[k.name] = Times{};
        }
        begin_case(c);
        return false;
      }
      if (!sample(c, kTurnFrames)) return false;
      c.begun = false;
      (f.index == 0 ? f.off : f.on).push_back(mean(c.turn_ms));
      f.index = 1 - f.index;
      if (f.index == 1 || f.on.size() < kPairs) return false;
      const double plain = middle_of(f.off);
      if (plain > kKeptMs && f.set < kSets && gadget_window_.is_open()) {
        f.sets += "set " + std::to_string(f.set) + ": the plain game's middle turn " + num(plain, 2) + " ms a frame (" +
                  num(kPeriodMs, 2) + " the board's), the computer too busy to tell, so measured again; ";
        f.off.clear();
        f.on.clear();
        return false;
      }
      return true;
    });
    // With vsync: reported, not compared.
    for (const bool dash : {false, true}) {
      auto c = std::make_shared<TimedCase>();
      c->name = dash ? "game screen with vsync, dashboard on" : "game screen with vsync, no dashboard";
      c->dash = dash;
      c->vsync = true;
      S_.push_back([c, begin_case, sample] {
        if (!c->begun) {
          begin_case(*c);
          return false;
        }
        return sample(*c, 300);
      });
    }
    run([this, &P, turns, mean] {
      SDL_SetRenderVSync(renderer_, 0);
      real_timing_ = false;
      const bool opened = gadget_window_.is_open();
      settings_.gadget_screen = ScreenChoice{};
      update_gadget_screen();
      gadget_measure_ = false;
      const TimedTurns &f = *turns;
      const Times &on = P.times[f.cases[1].name];
      std::vector<double> diff;
      std::string pairs;
      for (size_t i = 0; i < f.on.size() && i < f.off.size(); ++i) {
        diff.push_back(f.on[i] - f.off[i]);
        pairs += (pairs.empty() ? "" : " ") + num(f.off[i], 2) + "/" + num(f.on[i], 2);
      }
      const double plain = middle_of(f.off), cost = middle_of(diff);
      const bool kept = !f.off.empty() && plain <= kKeptMs;
      // Its drawing's time on the processor, a board frame of the turns with it (drawn once a frame at most in play).
      double cpu_sum = 0;
      for (const double v : on.draw_cpu_ms) cpu_sum += v;
      const double cpu = on.frame_ms.empty() ? 0.0 : cpu_sum / static_cast<double>(on.frame_ms.size());
      const bool drawn = !on.draw_ms.empty() && f.on.size() >= kPairs;
      // The board's rate held with it as without it: by the clock where the plain game kept the board's pace; where the
      // computer did not let it in any set, by what the dashboard asks of the processor.
      const bool held = drawn && (kept ? cost < kMostMs : cpu < kMostCpuMs);
      // Where this system makes no second window for a hidden test (a headless driver), nothing could be measured: said
      // so, and the gadgets stayed beside the game (the cases' frame times are still those of the loop).
      const bool none = !opened && on.draw_ms.empty() && !gadgets_.away();
      P.check("frame times", opened ? held : none,
              std::string(opened ? "a real hidden window drew it" : "no second window could be made here, so the dashboard was not measured") +
                  "; " + f.sets + "set " + std::to_string(f.set) + " of at most " + std::to_string(kSets) + ": " +
                  std::to_string(f.on.size()) + " pairs of turns of " + std::to_string(kTurnFrames) +
                  " board frames, mean frame without/with it (ms): " + pairs + "; it cost the board's frames " +
                  num(cost, 2) + " ms in the middle pair (less than " + num(kMostMs, 0) + " wanted); the plain game " +
                  (kept ? "kept the board's pace (its middle turn " + num(plain, 2) + " ms, the board's " + num(kPeriodMs, 2) + ")"
                        : "did NOT keep the board's pace in any set (its middle turn " + num(plain, 2) + " ms, the board's " +
                              num(kPeriodMs, 2) + "): judged by its drawing's time on the processor instead") +
                  "; its drawing took " + num(cpu, 2) + " ms of the processor a board frame (" + std::to_string(on.draw_cpu_ms.size()) +
                  " drawings in " + std::to_string(on.frame_ms.size()) + " frames; at most " + num(kMostCpuMs, 2) +
                  " where judged by it)");
    });
  }
  run([this] { quit_ = true; });
}

// Its group and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct GadgetScreenSteps;
}  // namespace

template <>
void App::group_steps<GadgetScreenSteps>() {
  add_gadget_screen_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps([](int p) { return p >= kDashIbaraPhase && p <= kDashPinkPhase; },
                                                         &App::group_steps<GadgetScreenSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("gadget-screen", 390, [](SelftestRun &r) {
  gadget_screen_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
