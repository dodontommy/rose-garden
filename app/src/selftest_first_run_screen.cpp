// The first-start guide's page of screens (the group `first-run-screen`): the guide on made-up screens (displays.h,
// MadeUpScreens), so its window stays hidden and is only asked for; the canvas takes the size of the screen it is asked
// onto, as a player's full-screen window does, so the guide lays itself out for each. Three starts:
//   1. three screens, a wide one at each side of the main one and the right-hand one upright: the page drawn with each
//      in its place, shape and proportion, the main one marked, nothing chosen; the upright one chosen from the keys
//      (the guide upright, kept); the main one from the pad, let run out; the left one with the mouse, pulled out while
//      asked; the main one from the stick, kept from the pad; the orientation after a wide screen and after the upright
//      one (no turning needed, and said); then Settings > Display > Screen opening the same drawing.
//   2. two wide screens side by side: the page with two, Down to the next one, Back on the question, Skip.
//   3. the same folder again: the guide done, nothing asked.
// Pictures of the page on a wide and an upright screen, in English and Japanese, each measured for words that run out
// or overlap.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using selftest::push_key;
constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture (as app_selftest.cpp)
constexpr int kThreePhase = 62, kTwoPhase = 63, kOncePhase = 64;

// The steps, in the order they are reported.
const char *const kSteps[] = {"first-run-screen-three",       "first-run-screen-keys",  "first-run-screen-runs-out",
                              "first-run-screen-unplugged",   "first-run-screen-stick", "first-run-screen-orientation",
                              "first-run-screen-settings",    "first-run-screen-two",   "first-run-screen-once"};

struct Check {
  std::string what;
  bool ok = false;
  std::string detail;
};

struct Probe {
  MadeUpScreens screens;
  std::map<std::string, std::vector<Check>> checks;  // by step
  std::map<std::string, std::string> shots;          // by step: its picture
  bool ran[3] = {false, false, false};
  void check(const std::string &step, const std::string &what, bool ok, const std::string &detail) {
    checks[step].push_back({what, ok, detail});
  }
};
Probe g_fp;

ScreenInfo made_up(SDL_DisplayID id, const char *name, int x, int y, int w, int h, bool primary) {
  ScreenInfo s;
  s.id = id;
  s.name = name;
  s.bounds = {x, y, w, h};
  s.usable = {x, y, w, h - 48};
  s.mode_w = w;
  s.mode_h = h;
  s.refresh = 60;
  s.primary = primary;
  return s;
}

// Numbered left to right: 1 BenQ (2560 x 1440), 2 LG (1920 x 1080, the main one), 3 DELL upright (1080 x 1920); their
// feet in a line, as screens of different heights stand on a desk.
constexpr SDL_DisplayID kLeft = 201, kMain = 202, kTall = 203, kSecond = 204;
std::vector<ScreenInfo> three_screens() {
  return {made_up(kTall, "DELL U2419H", 1920, -840, 1080, 1920, false),
          made_up(kMain, "LG ULTRAGEAR", 0, 0, 1920, 1080, true),
          made_up(kLeft, "BenQ PD2700U", -2560, -360, 2560, 1440, false)};
}
std::vector<ScreenInfo> two_screens() {
  return {made_up(kMain, "LG ULTRAGEAR", 0, 0, 1920, 1080, true),
          made_up(kSecond, "ASUS VG279Q", 1920, 0, 1920, 1080, false)};
}

void push_display(Uint32 type, SDL_DisplayID id) {
  SDL_Event e{};
  e.type = type;
  e.display.timestamp = SDL_GetTicksNS();
  e.display.displayID = id;
  SDL_PushEvent(&e);
}

std::string ask_text(const WindowAsk &a) {
  return (a.number ? "screen " + std::to_string(a.number) : std::string("the system's choice")) + " (" + a.why + ")";
}

}  // namespace

namespace {
struct FirstRunScreenSteps;
}  // namespace

template <>
void App::group_steps<FirstRunScreenSteps>() {
  auto &S_ = st_->script;
  Probe &P = g_fp;
  const int phase = opt_.selftest_phase;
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
  // A pad button held for three loops (the menus poll the d-pad), then let go.
  auto pad = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(6));
  };
  // The left stick pushed left for three loops, then let go.
  auto stick_left = [&] {
    S_.push_back([this] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualAxis(st_->pad, SDL_GAMEPAD_AXIS_LEFTX, -32767);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualAxis(st_->pad, SDL_GAMEPAD_AXIS_LEFTX, 0);
      return true;
    });
    S_.push_back(wait(6));
  };
  auto mark = std::make_shared<size_t>(0);
  auto set_mark = [&, mark] { run([this, mark] { *mark = window_asks_.size(); }); };
  auto asks_since = [this, mark] {
    return std::vector<WindowAsk>(
        window_asks_.begin() + static_cast<std::ptrdiff_t>(std::min(*mark, window_asks_.size())), window_asks_.end());
  };
  auto asks_text = [](const std::vector<WindowAsk> &v) {
    std::string t;
    for (const WindowAsk &a : v) t += (t.empty() ? "" : ", ") + ask_text(a);
    return t.empty() ? std::string("none") : t;
  };
  auto on_disk = [this] {
    std::string w;
    return load_settings(opt_.data, w);
  };
  auto canvas = [this] { return std::to_string(canvas_w_) + " x " + std::to_string(canvas_h_); };
  // The canvas drawn now, its words measured: what runs out or overlaps, and whether each of `want` is drawn (in
  // `region`, where one is named).
  // `words`: the program's words wanted too, in the language in use when the picture is taken.
  auto picture = [this, &P](const std::string &step, const std::string &file, std::vector<std::string> fixed,
                            std::vector<S> words, const char *region) {
    return [this, &P, step, file, fixed, words, region] {
      std::vector<std::string> want = fixed;
      for (const S w : words) want.push_back(tr(w));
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
      const bool wrote = read && write_png(st_->out / file, rgb, w, h);
      if (wrote && !P.shots.count(step)) P.shots[step] = file;
      std::string missing;
      for (const std::string &x : want) {
        bool found = false;
        for (const InkBox &b : boxes)
          if (b.text.find(x) != std::string::npos && (!region || b.region == region)) found = true;
        if (!found) missing += (missing.empty() ? "" : ", ") + std::string("\"") + x + "\"";
      }
      const std::vector<std::string> trouble = selftest::ink_problems(boxes, w, h);
      std::string t;
      for (size_t i = 0; i < trouble.size() && i < 4; ++i) t += (i ? "; " : "") + trouble[i];
      P.check(step, file, wrote && missing.empty() && trouble.empty(),
              std::to_string(w) + " x " + std::to_string(h) + ", " +
                  (missing.empty() ? std::string("shows what it should") : "does NOT show " + missing) +
                  (region ? std::string(" in ") + region : std::string()) +
                  (trouble.empty() ? ", every line whole and clear of the others" : ", " + t) +
                  (wrote ? "" : ", the picture could not be written"));
      return true;
    };
  };
  auto ja = [] { return [] { set_language("ja"); return true; }; };
  auto en = [] { return [] { set_language("en"); return true; }; };
  // A choice moved the game at once and asks to keep it; settings.toml waits for the answer.
  auto moved = [&, asks_since, asks_text, on_disk](const std::string &step, const std::string &what, SDL_DisplayID to,
                                                   int number) {
    S_.push_back(wait(8));
    S_.push_back([this, &P, step, what, to, number, asks_since, asks_text, on_disk] {
      const auto asks = asks_since();
      const bool ok_move = asks.size() == 1 && asks[0].display == to && asks[0].number == number && asks[0].why == "choice";
      const bool not_yet = !(on_disk().screen == settings_.screen);
      P.check(step, what, ok_move && ui_->asking_screen() && not_yet && screen_on_ == to,
              "asked for: " + asks_text(asks) + "; the question " + (ui_->asking_screen() ? "is asked" : "is NOT asked") +
                  "; settings.toml " + (not_yet ? "waits for the answer" : "ALREADY holds it"));
      return true;
    });
  };
  auto art_ready = [this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };

  run([this] { st_->canvas_follows_screen = true; });
  S_.push_back(art_ready);
  S_.push_back(wait(kSettle));

  if (phase == kOncePhase) {
    // The guide done: the menus open on the title menu, and nothing asks for a screen.
    S_.push_back(wait(60));
    run([this, &P, asks_text] {
      P.ran[2] = true;
      const bool title = mode_ == Mode::kMenu && ui_->page() == Page::kTitle;
      P.check("first-run-screen-once", "not asked again",
              title && settings_.first_run_done && screens_.size() == 2 && window_asks_.size() == 1 &&
                  !ui_->asking_screen(),
              std::string(title ? "opens on the title menu" : "does NOT open on the title menu") + " with " +
                  std::to_string(screens_.size()) + " screens connected; the window asked for: " +
                  asks_text(window_asks_));
      quit_ = true;
    });
    return;
  }

  // Welcome, then the screen step: with two or more screens it begins with the page of screens.
  run([this, &P, phase] {
    P.ran[phase == kThreePhase ? 0 : 1] = true;
    P.check(phase == kThreePhase ? "first-run-screen-three" : "first-run-screen-two", "the guide",
            ui_->page() == Page::kWelcome, ui_->page() == Page::kWelcome ? "opens on Welcome" : "does NOT open on Welcome");
  });
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(kSettle));

  if (phase == kTwoPhase) {
    const std::string st = "first-run-screen-two";
    run([this, &P, st, asks_text] {
      const bool page = ui_->page() == Page::kScreenChoice && !ui_->screen_choice_in_settings();
      P.check(st, "the page of screens", page && ui_->screens_drawn() == 2 && settings_.screen.automatic &&
                                             window_asks_.size() == 1 && window_display() == kMain,
              std::string(page ? "the guide's page of screens" : "NOT the page of screens") + ", " +
                  std::to_string(ui_->screens_drawn()) + " drawn, the guide on " + screen_shown(window_display()) +
                  ", the choice " + (settings_.screen.automatic ? "still Automatic" : "MADE") +
                  "; asked for: " + asks_text(window_asks_));
    });
    S_.push_back(picture(st, "first-run-screen-two-en.png", {"ASUS VG279Q"}, {S::kScreensHere}, "the screens"));
    // The wheel turned both ways: nothing scrolls, nothing is chosen.
    set_mark();
    run([this] {
      ui_->wheel(-1);
      ui_->wheel(1);
    });
    S_.push_back(wait(6));
    run([this, &P, st, asks_since, asks_text] {
      P.check(st, "the wheel", asks_since().empty() && !ui_->asking_screen() && settings_.screen.automatic,
              "asked for: " + asks_text(asks_since()) + "; the choice " +
                  (settings_.screen.automatic ? "still Automatic" : "MADE"));
    });
    // Up from the first of two side by side: none that way. Down: the next one.
    set_mark();
    S_.push_back(key(SDL_SCANCODE_UP));
    S_.push_back(wait(6));
    run([this, &P, st, asks_since, asks_text] {
      P.check(st, "Up with none above", asks_since().empty() && !ui_->asking_screen(),
              "asked for: " + asks_text(asks_since()));
    });
    S_.push_back(key(SDL_SCANCODE_DOWN));
    moved(st, "Down to the next", kSecond, 2);
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // Back on the question: back to the first
    S_.push_back(wait(8));
    run([this, &P, st, asks_since, asks_text] {
      const auto asks = asks_since();
      const bool back = asks.size() == 2 && asks[1].display == kMain && window_display() == kMain;
      P.check(st, "Back on the question", back && !ui_->asking_screen() && settings_.screen.automatic &&
                                              ui_->page() == Page::kScreenChoice,
              "asked for: " + asks_text(asks) + "; the choice " +
                  (settings_.screen.automatic ? "Automatic again" : "NOT Automatic"));
    });
    S_.push_back(key(SDL_SCANCODE_TAB));  // Skip
    S_.push_back(wait(30));
    run([this, &P, st, on_disk] {
      const Settings disk = on_disk();
      P.check(st, "Skip", ui_->page() == Page::kTitle && disk.first_run_done && disk.screen.automatic,
              std::string(ui_->page() == Page::kTitle ? "on the title menu" : "NOT on the title menu") +
                  ", settings.toml " + (disk.first_run_done ? "records the guide done" : "does NOT record the guide"));
      quit_ = true;
    });
    return;
  }

  // Three screens.
  {
    const std::string st = "first-run-screen-three";
    run([this, &P, st, asks_text, canvas] {
      const bool page = ui_->page() == Page::kScreenChoice && !ui_->screen_choice_in_settings();
      P.check(st, "the page of screens", page && ui_->screens_drawn() == 3 && settings_.screen.automatic &&
                                             window_asks_.size() == 1 && window_display() == kMain &&
                                             canvas_w_ == 1920 && canvas_h_ == 1080,
              std::string(page ? "the guide's page of screens" : "NOT the page of screens") + ", " +
                  std::to_string(ui_->screens_drawn()) + " drawn, the guide on " + screen_shown(window_display()) +
                  " (" + canvas() + "), the choice " + (settings_.screen.automatic ? "still Automatic" : "MADE") +
                  "; asked for: " + asks_text(window_asks_));
      // Each where it stands: in its proportions, in order from the left, their feet in a line, the upright one's top
      // above the others'.
      SDL_FRect r[3]{};
      bool all = true;
      for (int i = 0; i < 3; ++i) all = ui_->target_rect(10, i, r[i]) && all;
      std::string d;
      bool shapes = all;
      for (int i = 0; i < 3 && all; ++i) {
        const ScreenInfo &s = screens_[static_cast<size_t>(i)];
        // The rectangle is the screen less a margin of a few pixels at each side (the room between neighbours).
        const float want = static_cast<float>(s.bounds.w) / static_cast<float>(s.bounds.h);
        const float got = (r[i].w + 14) / (r[i].h + 14);
        shapes = shapes && std::abs(got / want - 1) < 0.06f;
        char b[96];
        std::snprintf(b, sizeof b, "%s%d: %.0f x %.0f at %.0f,%.0f", i ? "; " : "", i + 1, r[i].w, r[i].h, r[i].x, r[i].y);
        d += b;
      }
      const bool order = all && r[0].x + r[0].w < r[1].x && r[1].x + r[1].w < r[2].x;
      const bool feet = all && std::abs((r[0].y + r[0].h) - (r[1].y + r[1].h)) <= 2 &&
                        std::abs((r[2].y + r[2].h) - (r[1].y + r[1].h)) <= 2;
      const bool tops = all && r[2].y < r[0].y && r[0].y < r[1].y;
      // The sizes in proportion: the 2560-wide one 4/3 as wide as the 1920-wide one.
      const bool sizes = all && std::abs((r[0].w + 14) / (r[1].w + 14) - 4.0f / 3.0f) < 0.05f;
      P.check(st, "in place", shapes && order && feet && tops && sizes,
              d + (shapes ? "" : "; NOT in their proportions") + (order ? "" : "; NOT in order") +
                  (feet ? "" : "; their feet NOT in a line") + (tops ? "" : "; their tops NOT as they stand") +
                  (sizes ? "" : "; their sizes NOT in proportion"));
    });
    S_.push_back(picture(st, "first-run-screen-wide-en.png",
                         {"LG ULTRAGEAR", "BenQ PD2700U", "DELL U2419H", "1080 x 1920", "Upright"},
                         {S::kScreensHere}, "the screens"));
    S_.push_back(ja());
    S_.push_back(wait(2));
    // (On the narrow upright screen its note may stand on two lines: its first word is looked for.)
    S_.push_back(picture(st, "first-run-screen-wide-ja.png", {"DELL U2419H", "縦置き"}, {S::kScreensHere},
                         "the screens"));
    S_.push_back(en());
    S_.push_back(wait(2));
  }

  // The orientation turned first (Right: 90 degrees), then back to the page of screens: an upright screen chosen sets
  // it upright again.
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(kSettle));
  S_.push_back(key(SDL_SCANCODE_RIGHT));
  S_.push_back(wait(4));
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(kSettle));
  {
    const std::string st = "first-run-screen-keys";
    run([this, &P, st] {
      P.check(st, "turned, then back", settings_.rotation == 90 && ui_->page() == Page::kScreenChoice,
              "the orientation " + std::to_string(settings_.rotation) + " degrees, " +
                  (ui_->page() == Page::kScreenChoice ? "back on the page of screens" : "NOT back on the page"));
    });
    set_mark();
    S_.push_back(key(SDL_SCANCODE_RIGHT));
    moved(st, "Right to the upright one", kTall, 3);
    S_.push_back(wait(kSettle));
    run([this, &P, st, canvas] {
      // The choice alone turns nothing: a choice sent back must leave the turn as the player set it.
      P.check(st, "laid out upright", canvas_w_ == 1080 && canvas_h_ == 1920 && settings_.rotation == 90,
              "the guide " + canvas() + ", the orientation still " + std::to_string(settings_.rotation) +
                  " degrees while asked");
    });
    S_.push_back(picture(st, "first-run-screen-ask-upright-en.png", {"DELL U2419H"}, {}, "the screen question"));
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Keep
    S_.push_back(wait(8));
    run([this, &P, st, on_disk] {
      const Settings disk = on_disk();
      P.check(st, "kept", !ui_->asking_screen() && screen_on_ == kTall && disk.screen == settings_.screen &&
                              disk.screen.name == "DELL U2419H",
              "kept on " + screen_shown(screen_on_) + "; settings.toml holds " +
                  (disk.screen.automatic ? std::string("Automatic") : disk.screen.name));
    });
    S_.push_back(wait(kSettle));
    S_.push_back(picture(st, "first-run-screen-upright-en.png", {"DELL U2419H"}, {S::kScreensUpright, S::kScreensHere},
                         "the screens"));
    S_.push_back(ja());
    S_.push_back(wait(2));
    S_.push_back(picture(st, "first-run-screen-upright-ja.png", {"DELL U2419H"}, {S::kScreensUpright, S::kScreensHere},
                         "the screens"));
    S_.push_back(en());
    S_.push_back(wait(2));
  }
  // The pad: Left to the main one; nothing answered for ten seconds: back on the upright one by itself.
  {
    const std::string st = "first-run-screen-runs-out";
    set_mark();
    pad(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    moved(st, "the d-pad's Left to the main one", kMain, 2);
    run([this, &P, st, canvas] {
      P.check(st, "laid out wide", canvas_w_ == 1920 && canvas_h_ == 1080, "the guide " + canvas());
    });
    S_.push_back([this] { return !ui_->asking_screen() || st_->stage_frames > 60 * 14; });
    S_.push_back(wait(8));
    run([this, &P, st, asks_since, asks_text, on_disk, canvas] {
      const auto asks = asks_since();
      const bool back = asks.size() == 2 && asks[1].display == kTall && asks[1].why == "no answer";
      const Settings disk = on_disk();
      P.check(st, "no answer in ten seconds",
              back && !ui_->asking_screen() && screen_on_ == kTall && disk.screen.name == "DELL U2419H" &&
                  ui_->page() == Page::kScreenChoice && canvas_w_ == 1080 && settings_.rotation == 90 &&
                  disk.rotation == 90,
              "asked for: " + asks_text(asks) + "; the guide back on " + screen_shown(screen_on_) + " (" + canvas() +
                  "); the orientation " + std::to_string(settings_.rotation) + " degrees, settings.toml " +
                  std::to_string(disk.rotation));
    });
  }
  // The mouse: the left one clicked; pulled out while the question is asked.
  {
    const std::string st = "first-run-screen-unplugged";
    set_mark();
    run([this, &P, st] {
      float x = 0, y = 0;
      const bool found = ui_->target(10, 0, x, y);
      if (found) ui_->mouse_down(x, y, SDL_BUTTON_LEFT);
      P.check(st, "a click", found, found ? "clicked screen 1" : "screen 1 NOT drawn as a target");
    });
    moved(st, "clicked to the left one", kLeft, 1);
    run([this, &P, st, canvas] {
      P.check(st, "laid out for it", canvas_w_ == 2560 && canvas_h_ == 1440, "the guide " + canvas());
      g_fp.screens.set.erase(std::remove_if(g_fp.screens.set.begin(), g_fp.screens.set.end(),
                                            [](const ScreenInfo &x) { return x.id == kLeft; }),
                             g_fp.screens.set.end());
      push_display(SDL_EVENT_DISPLAY_REMOVED, kLeft);
    });
    S_.push_back(wait(kSettle));
    run([this, &P, st, asks_since, asks_text, canvas] {
      const auto asks = asks_since();
      const bool back = asks.size() == 2 && asks[1].display == kTall;
      P.check(st, "pulled out while asked",
              back && !ui_->asking_screen() && screen_on_ == kTall && screens_.size() == 2 &&
                  ui_->page() == Page::kScreenChoice && ui_->screens_drawn() == 2 &&
                  settings_.screen.name == "DELL U2419H" && canvas_w_ == 1080,
              "asked for: " + asks_text(asks) + "; the guide on " + screen_shown(screen_on_) + " (" + canvas() + "), " +
                  std::to_string(ui_->screens_drawn()) + " screens drawn; the note says \"" + note_ + "\"");
    });
  }
  // The stick: left to the main one (now screen 1); kept from the pad.
  {
    const std::string st = "first-run-screen-stick";
    set_mark();
    stick_left();
    moved(st, "the stick's left to the main one", kMain, 1);
    pad(SDL_GAMEPAD_BUTTON_SOUTH);
    S_.push_back(wait(8));
    run([this, &P, st, on_disk, canvas] {
      const Settings disk = on_disk();
      P.check(st, "kept from the pad",
              !ui_->asking_screen() && screen_on_ == kMain && disk.screen.name == "LG ULTRAGEAR" && canvas_w_ == 1920,
              "kept on " + screen_shown(screen_on_) + " (" + canvas() + "); settings.toml holds " +
                  (disk.screen.automatic ? std::string("Automatic") : disk.screen.name));
    });
  }
  // The orientation after a wide screen (as it was), then after the upright one (no turning needed, said).
  {
    const std::string st = "first-run-screen-orientation";
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    S_.push_back([this, &P, st, picture] {
      picture(st, "first-run-screen-orientation-wide-en.png", {}, {S::kScreenTitle}, nullptr)();
      P.check(st, "after a wide screen", ui_->page() == Page::kOrientation && !ui_->upright_note_drawn(),
              std::string(ui_->page() == Page::kOrientation ? "the orientation" : "NOT the orientation") + ", " +
                  (ui_->upright_note_drawn() ? "SAYS it needs no turning" : "with its four turns as before"));
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(kSettle));
    S_.push_back(key(SDL_SCANCODE_RIGHT));
    S_.push_back(wait(8));
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Keep
    S_.push_back(wait(8));
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Next
    S_.push_back(wait(kSettle));
    run([this, &P, st, canvas] {
      P.check(st, "after the upright one",
              ui_->page() == Page::kOrientation && ui_->upright_note_drawn() && settings_.rotation == 0 &&
                  ui_->selection(Page::kOrientation) == 0 && screen_on_ == kTall && canvas_h_ > canvas_w_,
              std::string(ui_->page() == Page::kOrientation ? "the orientation" : "NOT the orientation") + " on " +
                  screen_shown(screen_on_) + " (" + canvas() + "), " +
                  (ui_->upright_note_drawn() ? "saying it needs no turning" : "NOT saying it needs no turning") +
                  ", " + std::to_string(settings_.rotation) + " degrees");
    });
    S_.push_back(picture(st, "first-run-screen-orientation-upright-en.png", {"Screen 2 stands upright"}, {}, nullptr));
    S_.push_back(ja());
    S_.push_back(wait(2));
    S_.push_back(picture(st, "first-run-screen-orientation-upright-ja.png", {"画面2は縦置きです"}, {}, nullptr));
    S_.push_back(en());
    S_.push_back(wait(2));
    S_.push_back(key(SDL_SCANCODE_RETURN));  // the controls
    S_.push_back(wait(kSettle));
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Finish
    S_.push_back(wait(30));
    run([this, &P, st, on_disk] {
      const Settings disk = on_disk();
      P.check(st, "the guide done", ui_->page() == Page::kTitle && disk.first_run_done && disk.rotation == 0 &&
                                        disk.screen.name == "DELL U2419H",
              std::string(ui_->page() == Page::kTitle ? "on the title menu" : "NOT on the title menu") +
                  ", settings.toml: the guide " + (disk.first_run_done ? "done" : "NOT done") + ", screen " +
                  (disk.screen.automatic ? std::string("Automatic") : disk.screen.name));
    });
  }
  // Settings > Display > Screen opens the same drawing; a screen chosen there moves the game as the guide's does.
  {
    const std::string st = "first-run-screen-settings";
    run([this] {
      ui_->open(Page::kSettings);
      ui_->set_tab(0);
      ui_->set_more(true);
    });
    S_.push_back(wait(kSettle));
    S_.push_back([this] {
      // The Screen row behind More (ui.cpp, Ui::items): the third.
      const int at = ui_->selection(Page::kSettings);
      if (at == 2) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > 2 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > 2 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return st_->stage_frames > 200;
    });
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    run([this, &P, st] {
      const bool page = ui_->page() == Page::kScreenChoice && ui_->screen_choice_in_settings();
      P.check(st, "the Screen row", page && ui_->screens_drawn() == 2,
              std::string(page ? "opens the page of screens" : "does NOT open the page of screens") + ", " +
                  std::to_string(ui_->screens_drawn()) + " drawn");
    });
    S_.push_back(picture(st, "settings-screens-upright-en.png", {"LG ULTRAGEAR"}, {S::kScreensHere}, "the screens"));
    S_.push_back(ja());
    S_.push_back(wait(2));
    S_.push_back(picture(st, "settings-screens-upright-ja.png", {"LG ULTRAGEAR"}, {S::kScreensHere}, "the screens"));
    S_.push_back(en());
    S_.push_back(wait(2));
    set_mark();
    S_.push_back(key(SDL_SCANCODE_LEFT));
    moved(st, "Left to the main one", kMain, 1);
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Keep
    S_.push_back(wait(kSettle));
    S_.push_back(picture(st, "settings-screens-wide-en.png", {"DELL U2419H", "Upright"}, {}, "the screens"));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(kSettle));
    run([this, &P, st, on_disk] {
      const Settings disk = on_disk();
      P.check(st, "kept, and back", ui_->page() == Page::kSettings && disk.screen.name == "LG ULTRAGEAR" &&
                                        ui_->row_value(S::kScreenPick) == "1: LG ULTRAGEAR, 1920 x 1080",
              std::string(ui_->page() == Page::kSettings ? "back on Settings" : "NOT back on Settings") +
                  ", the row says \"" + ui_->row_value(S::kScreenPick) + "\"");
      quit_ = true;
    });
  }
}

namespace {

void first_run_screen_selftests(SelftestRun &r) {
  SelftestLog &log = r.log;
  if (!r.options.game) {
    for (const char *s : kSteps) log.steps.push_back({s, false, "", "no ROM set given"});
    return;
  }
  g_fp = Probe{};
  for (int i = 0; i < 2; ++i) {
    // The guide on three screens; then on two, in a folder the third start opens again with the guide done.
    const std::filesystem::path data =
        r.with_art_from(r.art, i == 0 ? "selftest-first-run-screen" : "selftest-first-run-screen-two");
    Settings s;
    s.gadget_layout = GadgetLayout::kOff;
    save_settings(data, s);
    g_fp.screens.set = i == 0 ? three_screens() : two_screens();
    Options o = r.options;
    o.selftest_phase = i == 0 ? kThreePhase : kTwoPhase;
    o.log = &log;
    o.data = data;
    o.screens = &g_fp.screens;
    {
      App app(std::move(o));
      app.run();
    }
    if (i == 1) {
      g_fp.screens.set = two_screens();
      Options again = r.options;
      again.selftest_phase = kOncePhase;
      again.log = &log;
      again.data = data;
      again.screens = &g_fp.screens;
      App app(std::move(again));
      app.run();
    }
  }
  for (const char *name : kSteps) {
    SelftestLog::Step step{name, true, "", ""};
    const auto it = g_fp.checks.find(name);
    if (it == g_fp.checks.end() || it->second.empty()) {
      step.ok = false;
      step.note = "its start did NOT reach it";
    }
    if (it != g_fp.checks.end())
      for (const Check &c : it->second) {
        step.ok = step.ok && c.ok;
        step.note += (step.note.empty() ? "" : "; ") + std::string(c.ok ? "" : "FAILED ") + c.what + ": " + c.detail;
      }
    if (const auto s = g_fp.shots.find(name); s != g_fp.shots.end()) step.shot = s->second;
    log.steps.push_back(step);
  }
}

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return p == kThreePhase || p == kTwoPhase || p == kOncePhase; },
                   &App::group_steps<FirstRunScreenSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("first-run-screen", 385, first_run_screen_selftests);

}  // namespace

}  // namespace rg
