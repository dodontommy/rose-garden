// The screen picker's self-test (the group `screen-picker`, step `screen-picker`): Settings > Display > Screen on a
// made-up set of screens (displays.h, MadeUpScreens), so its window stays hidden and is only asked for, never shown or
// moved on a real screen. Two starts:
//   1. four screens, two of them of the same name, and the right-hand one of those remembered: the window is asked for
//      on it first, before any other; the Screen row and its words; a choice kept from the keyboard, one that runs out,
//      one sent back from the pad and one kept with the mouse; every window mode, F11 and Alt+Enter on the screen
//      chosen; Automatic; a credit whose screen is pulled out (paused on one that is left, nothing lost) and plugged in
//      again (it stays), the other of its name not taken for it; the screen the game is on changing its size and
//      scale; then, with Automatic, the screen it is on pulled out (paused on one that is left).
//   2. the screen remembered not connected, its twin connected: the window where the system puts it, the choice kept,
//      the row saying so; then down to one screen with none remembered: the row is gone.
// Pictures of the row and of the panel in English and Japanese, each measured for words that run out or overlap.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "png.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using selftest::push_key;
constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture (as app_selftest.cpp)

struct Check {
  std::string what;
  bool ok = false;
  std::string detail;
};

struct ScreenProbe {
  MadeUpScreens screens;
  std::vector<Check> checks;
  bool ran[2] = {false, false};
  // The pictures: the row and the panel, in English and Japanese (each the canvas, read back).
  std::vector<uint8_t> pics[4];
  int pic_w = 0, pic_h = 0;
  void check(const std::string &what, bool ok, const std::string &detail) { checks.push_back({what, ok, detail}); }
};
ScreenProbe g_probe;

ScreenInfo made_up(SDL_DisplayID id, const char *name, int x, int y, int w, int h, float scale, float hz, bool primary) {
  ScreenInfo s;
  s.id = id;
  s.name = name;
  s.bounds = {x, y, w, h};
  s.usable = {x, y, w, h - 48};  // a task bar along the foot
  s.mode_w = w;
  s.mode_h = h;
  s.scale = scale;
  s.refresh = hz;
  s.primary = primary;
  return s;
}

// The screens, given in no order: numbered left to right they are 1 DELL (-1920), 2 LG ULTRAGEAR (0, the main one),
// 3 LG HDR 4K (2560, at 150%), 4 DELL (6400).
constexpr SDL_DisplayID kDellLeft = 104, kUltragear = 102, kHdr = 101, kDellRight = 103;
std::vector<ScreenInfo> four_screens() {
  return {made_up(kHdr, "LG HDR 4K", 2560, 0, 3840, 2160, 1.5f, 60, false),
          made_up(kUltragear, "LG ULTRAGEAR", 0, 0, 2560, 1440, 1.0f, 144, true),
          made_up(kDellRight, "DELL P2419H", 6400, 0, 1920, 1080, 1.0f, 60, false),
          made_up(kDellLeft, "DELL P2419H", -1920, 0, 1920, 1080, 1.0f, 60, false)};
}

const char *mode_word(WindowMode m) {
  return m == WindowMode::kWindowed ? "window" : m == WindowMode::kExclusive ? "exclusive" : "borderless";
}

std::string ask_text(const WindowAsk &a) {
  std::string t = std::string(mode_word(a.mode)) + " on " +
                  (a.number ? "screen " + std::to_string(a.number) : std::string("the system's choice")) + " (" +
                  a.why + ")";
  if (a.number && a.mode == WindowMode::kWindowed)
    t += " " + std::to_string(a.rect.w) + "x" + std::to_string(a.rect.h) + " at " + std::to_string(a.rect.x) + "," +
         std::to_string(a.rect.y);
  if (a.mode == WindowMode::kExclusive && a.number)
    t += " " + std::to_string(a.mode_w) + "x" + std::to_string(a.mode_h) + " " +
         std::to_string(static_cast<int>(a.refresh + 0.5f)) + " Hz";
  return t;
}

void push_display(Uint32 type, SDL_DisplayID id) {
  SDL_Event e{};
  e.type = type;
  e.display.timestamp = SDL_GetTicksNS();
  e.display.displayID = id;
  SDL_PushEvent(&e);
}

void push_key_mod(SDL_Window *window, SDL_Scancode sc, SDL_Keymod mod) {
  for (const bool down : {true, false}) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.windowID = SDL_GetWindowID(window);
    e.key.scancode = sc;
    e.key.key = SDL_GetKeyFromScancode(sc, mod, false);
    e.key.mod = mod;
    e.key.down = down;
    SDL_PushEvent(&e);
  }
}

std::string text_of(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

void screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  SelftestLog::Step step{"screen-picker", false, "", ""};
  if (!options.game) {
    step.note = "no ROM set given";
    log.steps.push_back(step);
    return;
  }
  g_probe = ScreenProbe{};
  std::error_code ec;
  const std::filesystem::path data = options.data / "selftest-screens";
  std::filesystem::remove_all(data, ec);
  std::filesystem::create_directories(game_dir(data, "ibara") / "cache", ec);
  for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
    std::filesystem::copy_file(f.path(), game_dir(data, "ibara") / "cache" / f.path().filename(), ec);
  Settings s;
  s.first_run_done = true;
  s.gadget_layout = GadgetLayout::kOff;
  // Remembered: the right-hand one of the two of the same name (screen 4), by its name, size and place (and that two
  // had that name).
  s.screen = ScreenChoice{false, "DELL P2419H", 1920, 1080, 6400, 0, 2};
  for (int i = 0; i < 2; ++i) {
    // The first start on the four screens; the second on three, without the DELL remembered (its twin at -1920,0
    // still there). Each starts from the same settings.
    save_settings(data, s);
    g_probe.screens.set = four_screens();
    if (i == 1)
      g_probe.screens.set.erase(std::remove_if(g_probe.screens.set.begin(), g_probe.screens.set.end(),
                                               [](const ScreenInfo &x) { return x.id == kDellRight; }),
                                g_probe.screens.set.end());
    Options o = options;
    o.selftest_phase = i == 0 ? kScreenSelftestPhase : kScreenMissingSelftestPhase;
    o.log = &log;
    o.data = data;
    o.screens = &g_probe.screens;
    {
      App app(std::move(o));
      app.run();
    }
    // The log says which screen was chosen and which was used: names, sizes and places, nothing more.
    const std::string text = text_of(data / runlog::kFileName);
    if (i == 0) {
      const bool said = text.find("screen: chosen 4: DELL P2419H, 1920 x 1080 at 6400,0") != std::string::npos &&
                        text.find("; used 4: DELL P2419H, 1920 x 1080 at 6400,0") != std::string::npos;
      g_probe.check("log, first start", said,
                    said ? "rose-garden.log says screen 4 (DELL P2419H at 6400,0) was chosen and used"
                         : "rose-garden.log does NOT say the screen chosen and used");
      const bool moves = text.find("window: borderless full screen on screen 3: LG HDR 4K") != std::string::npos &&
                         text.find("(unplugged)") != std::string::npos;
      g_probe.check("log, moves", moves,
                    moves ? "and each move, the unplugged screen's among them" : "does NOT say each move");
    } else {
      const bool said =
          text.find("screen: chosen \"DELL P2419H\", 1920 x 1080 at 6400,0 (not connected); used where the system "
                    "puts the window") != std::string::npos;
      g_probe.check("log, second start", said,
                    said ? "rose-garden.log says the screen chosen is not connected and the system's is used"
                         : "rose-garden.log does NOT say the screen chosen is missing");
    }
  }
  // One picture of the four: the row (English, Japanese) over the panel (English, Japanese), each at half size.
  if (g_probe.pic_w > 0) {
    const int w = g_probe.pic_w, h = g_probe.pic_h, hw = w / 2, hh = h / 2;
    std::vector<uint32_t> sheet(static_cast<size_t>(w) * h, 0);
    for (int q = 0; q < 4; ++q) {
      const std::vector<uint8_t> &src = g_probe.pics[q];
      if (src.size() < static_cast<size_t>(w) * h * 3) continue;
      const int ox = (q % 2) * hw, oy = (q / 2) * hh;
      for (int y = 0; y < hh; ++y)
        for (int x = 0; x < hw; ++x) {
          uint32_t px = 0;
          for (int c = 0; c < 3; ++c) {
            int sum = 0;
            for (int dy = 0; dy < 2; ++dy)
              for (int dx = 0; dx < 2; ++dx)
                sum += src[(static_cast<size_t>(2 * y + dy) * w + (2 * x + dx)) * 3 + c];
            px |= static_cast<uint32_t>(sum / 4) << (16 - 8 * c);
          }
          sheet[static_cast<size_t>(oy + y) * w + (ox + x)] = px;
        }
    }
    if (ibara::write_png(log.out / "screen-picker.png", sheet, w, h)) step.shot = "screen-picker.png";
  }
  bool ok = g_probe.ran[0] && g_probe.ran[1] && !step.shot.empty();
  std::string note;
  for (const Check &c : g_probe.checks) {
    ok = ok && c.ok;
    note += (note.empty() ? "" : "; ") + std::string(c.ok ? "" : "FAILED ") + c.what + ": " + c.detail;
  }
  if (!g_probe.ran[0] || !g_probe.ran[1]) note += "; a start did NOT reach its end";
  if (step.shot.empty()) note += "; the pictures could not be written";
  step.ok = ok;
  step.note = note;
  log.steps.push_back(step);
}

void App::add_screen_steps() {
  auto &S_ = st_->script;
  ScreenProbe &P = g_probe;
  const bool second = opt_.selftest_phase == kScreenMissingSelftestPhase;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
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
  auto run = [&](std::function<void()> f) {
    S_.push_back([f] {
      f();
      return true;
    });
  };
  // The Display page's row of `label`: its index, or -1.
  auto row_of = [this](S label) {
    if (ui_->page() != Page::kSettings || ui_->tab() != 0) return -1;
    // The rows in order (ui.cpp, Ui::items): the window mode among the everyday ones, the Screen row, when it is
    // there, behind More.
    if (label == S::kScreenPick) return ui_->screen_row() ? 2 : -1;
    if (label == S::kWindowMode) return 5;
    return -1;
  };
  auto select_row = [&, row_of](S label) {
    S_.push_back([this, label, row_of] {
      const int want = row_of(label);
      if (st_->stage_frames == 0 && ui_->page() == Page::kSettings) ui_->set_more(label == S::kScreenPick);
      if (want < 0) return st_->stage_frames > 60;
      const int at = ui_->selection(Page::kSettings);
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return st_->stage_frames > 200;
    });
    S_.push_back(wait(4));
  };
  // The asks since the mark, as words.
  auto mark = std::make_shared<size_t>(0);
  auto set_mark = [&, mark] { run([this, mark] { *mark = window_asks_.size(); }); };
  auto asks_since = [this, mark] {
    std::vector<WindowAsk> out(window_asks_.begin() + static_cast<std::ptrdiff_t>(std::min(*mark, window_asks_.size())),
                               window_asks_.end());
    return out;
  };
  auto asks_text = [](const std::vector<WindowAsk> &v) {
    std::string t;
    for (const WindowAsk &a : v) t += (t.empty() ? "" : ", ") + ask_text(a);
    return t.empty() ? std::string("none") : t;
  };
  auto on_disk = [this] {
    std::string w;
    return load_settings(opt_.data, w).screen;
  };
  // The canvas drawn now, its words measured: what runs out or overlaps (`region`: and whether `want` is drawn there).
  auto picture = [this, &P](int slot, const std::string &file, const std::string &want, const char *region) {
    return [this, &P, slot, file, want, region] {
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
      if (read && slot >= 0) {
        P.pics[slot] = rgb;
        P.pic_w = w;
        P.pic_h = h;
      }
      bool found = false;
      std::string seen;
      for (const InkBox &b : boxes) {
        if (b.text.find(want) != std::string::npos && (!region || b.region == region)) found = true;
        if (!region || b.region == region) seen += (seen.empty() ? "" : " | ") + b.text;
      }
      if (!found) seen = " (drawn: " + seen.substr(0, 400) + ")";
      else seen.clear();
      const std::vector<std::string> trouble = selftest::ink_problems(boxes, w, h);
      std::string t;
      for (size_t i = 0; i < trouble.size() && i < 4; ++i) t += (i ? "; " : "") + trouble[i];
      P.check(file, wrote && found && trouble.empty(),
              std::string(found ? "shows \"" + want + "\"" : "does NOT show \"" + want + "\"" + seen) +
                  (region ? std::string(" in ") + region : std::string()) +
                  (trouble.empty() ? ", every line whole and clear of the others" : ", " + t) +
                  (wrote ? "" : ", the picture could not be written"));
      return true;
    };
  };
  auto both_languages = [&](int slot, const std::string &base, const std::string &want_en, const std::string &want_ja,
                            const char *region) {
    S_.push_back(picture(slot, base + "-en.png", want_en, region));
    run([] { set_language("ja"); });
    S_.push_back(wait(2));
    S_.push_back(picture(slot + 1, base + "-ja.png", want_ja, region));
    run([] { set_language("en"); });
    S_.push_back(wait(2));
  };

  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });

  if (second) {
    // The screen remembered is not connected: the window where the system puts it, the choice kept, the row says so.
    run([this, &P, on_disk, asks_text] {
      P.ran[1] = true;
      const bool start = !window_asks_.empty() && window_asks_.front().display == 0 && window_asks_.front().why == "start";
      const ScreenChoice kept = on_disk();
      const bool twin_here = screens_.size() == 3 && screens_.front().id == kDellLeft;
      P.check("remembered screen missing", start && twin_here && !kept.automatic && kept.name == "DELL P2419H" &&
                                               screen_on_ == 0,
              "its twin (1: DELL P2419H at -1920,0) " + std::string(twin_here ? "connected" : "NOT connected") +
                  " and not taken for it; the window asked for: " + asks_text(window_asks_) +
                  "; settings.toml still holds " +
                  (kept.automatic ? std::string("Automatic") : kept.name + " at " + std::to_string(kept.x)));
      ui_->open(Page::kSettings);
      ui_->set_tab(0);
    });
    S_.push_back(wait(kSettle));
    select_row(S::kScreenPick);
    S_.push_back(wait(kSettle));
    run([this, &P] {
      const std::string v = ui_->row_value(S::kScreenPick);
      P.check("row, remembered missing", v == "DELL P2419H (not connected)", "the row says \"" + v + "\"");
    });
    // Pictures of the row saying so, in both languages.
    S_.push_back(picture(-1, "screen-row-missing-en.png", "not connected", "the settings rows"));
    run([] { set_language("ja"); });
    S_.push_back(wait(2));
    S_.push_back(picture(-1, "screen-row-missing-ja.png", "DELL P2419H", "the settings rows"));
    run([] { set_language("en"); });
    S_.push_back(wait(2));
    // Right from it, round to Automatic: nothing moves, nothing asked.
    set_mark();
    S_.push_back(key(SDL_SCANCODE_RIGHT));
    S_.push_back(wait(10));
    run([this, &P, asks_since, asks_text, on_disk] {
      const auto asks = asks_since();
      P.check("Automatic chosen", settings_.screen.automatic && on_disk().automatic && asks.empty() &&
                                      !ui_->asking_screen(),
              std::string("the choice is ") + (settings_.screen.automatic ? "Automatic" : "NOT Automatic") +
                  ", asked for since: " + asks_text(asks));
      // Down to one screen, none remembered: the row is gone.
      P.screens.set.erase(std::remove_if(P.screens.set.begin(), P.screens.set.end(),
                                         [](const ScreenInfo &x) { return x.id == kHdr || x.id == kDellLeft; }),
                          P.screens.set.end());
      push_display(SDL_EVENT_DISPLAY_REMOVED, kHdr);
      push_display(SDL_EVENT_DISPLAY_REMOVED, kDellLeft);
    });
    S_.push_back(wait(10));
    run([this, &P] {
      const int rows = ui_->entries(Page::kSettings);
      const std::string v = ui_->row_value(S::kScreenPick);
      P.check("one screen, none remembered", !ui_->screen_row() && rows == 4 && v.empty() && screens_.size() == 1,
              std::to_string(screens_.size()) + " screen connected: behind More the Display page has " + std::to_string(rows) +
                  " rows, " + (v.empty() ? "no Screen row" : "a Screen row (" + v + ")"));
      quit_ = true;
    });
    return;
  }

  // The first start: on the remembered screen of the two of the same name, before any other.
  run([this, &P, asks_text] {
    P.ran[0] = true;
    const bool first_there = !window_asks_.empty() && window_asks_.front().display == kDellRight &&
                             window_asks_.front().number == 4 && window_asks_.front().why == "start" &&
                             window_asks_.front().mode == WindowMode::kBorderless &&
                             window_asks_.front().rect.x == 6400 && window_asks_.front().rect.w == 1920;
    // The other of the same name, remembered by its own place, is told apart.
    const ScreenChoice other{false, "DELL P2419H", 1920, 1080, -1920, 0};
    const int i = find_screen(other, screens_);
    P.check("opens on the screen remembered", first_there && window_asks_.size() == 1,
            "asked for at start: " + asks_text(window_asks_) + " (the screen remembered, DELL P2419H at 6400,0)");
    P.check("two of the same name", i >= 0 && screens_[static_cast<size_t>(i)].id == kDellLeft,
            "DELL P2419H at -1920,0 is found as screen " + std::to_string(i + 1));
    ui_->open(Page::kSettings);
    ui_->set_tab(0);
  });
  S_.push_back(wait(kSettle));
  select_row(S::kScreenPick);
  S_.push_back(wait(kSettle));
  run([this, &P] {
    const std::string v = ui_->row_value(S::kScreenPick);
    P.check("row", ui_->screen_row() && ui_->entries(Page::kSettings) == 5 && v == "4: DELL P2419H, 1920 x 1080",
            "behind More the Display page has " + std::to_string(ui_->entries(Page::kSettings)) + " rows; Screen says \"" + v + "\"");
  });
  both_languages(0, "screen-row", "DELL P2419H", "DELL P2419H", "the settings rows");

  // A choice moves the game at once and asks to keep it; settings.toml keeps it only once kept.
  // `answer` answers it; `want_kept`: whether the choice is kept after.
  struct Choice {
    SDL_Scancode dir;
    SDL_DisplayID to;
    int number;
  };
  auto choose = [&, set_mark](Choice c, const char *what) {
    set_mark();
    S_.push_back(key(c.dir));
    S_.push_back(wait(8));
    S_.push_back([this, &P, c, what, asks_since, asks_text, on_disk] {
      const auto asks = asks_since();
      const bool moved = asks.size() == 1 && asks[0].display == c.to && asks[0].number == c.number &&
                         asks[0].why == "choice";
      const ScreenChoice disk = on_disk();
      const bool not_yet = !(disk == settings_.screen);
      P.check(std::string(what) + ", moved", moved && ui_->asking_screen() && not_yet,
              "asked for: " + asks_text(asks) + "; the panel " + (ui_->asking_screen() ? "asks" : "does NOT ask") +
                  "; settings.toml " + (not_yet ? "waits for the answer" : "ALREADY holds it"));
      return true;
    });
  };
  auto answered = [&](const char *what, bool kept, SDL_DisplayID back_to) {
    S_.push_back(wait(8));
    S_.push_back([this, &P, what, kept, back_to, asks_since, asks_text, on_disk] {
      const auto asks = asks_since();
      const ScreenChoice disk = on_disk();
      const int i = find_screen(settings_.screen, screens_);
      const SDL_DisplayID now = i >= 0 ? screens_[static_cast<size_t>(i)].id : 0;
      bool ok = !ui_->asking_screen() && disk == settings_.screen;
      std::string d;
      if (kept) {
        ok = ok && asks.size() == 1 && screen_on_ == asks[0].display;
        d = "kept: screen " + screen_shown(screen_on_) + ", settings.toml holds it";
      } else {
        const bool back = asks.size() == 2 && asks[1].display == back_to && now == back_to;
        ok = ok && back;
        d = "back on " + screen_shown(now) + " (asked for: " + asks_text(asks) + ")";
      }
      P.check(what, ok, d);
      return true;
    });
  };

  // Left: screen 3 (LG HDR 4K, at 150%). The panel, in both languages; kept from the keyboard.
  choose({SDL_SCANCODE_LEFT, kHdr, 3}, "choice 3");
  S_.push_back(wait(kSettle));
  both_languages(2, "screen-keep", "LG HDR 4K", "LG HDR 4K", "the screen question");
  S_.push_back(key(SDL_SCANCODE_RETURN));
  answered("kept from the keyboard", true, 0);
  // Left: screen 2; nothing answered for ten seconds: back on 3 by itself.
  choose({SDL_SCANCODE_LEFT, kUltragear, 2}, "choice 2");
  S_.push_back([this] { return !ui_->asking_screen() || st_->stage_frames > 60 * 14; });
  answered("no answer in ten seconds", false, kHdr);
  // Left: screen 2 again; the pad's d-pad to Go back, and A.
  choose({SDL_SCANCODE_LEFT, kUltragear, 2}, "choice 2 again");
  pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  run([this, &P] {
    P.check("pad moves to Go back", ui_->screen_ask_selection() == 1,
            std::string("the d-pad's right ") + (ui_->screen_ask_selection() == 1 ? "selects" : "does NOT select") +
                " Go back");
  });
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  answered("sent back from the pad", false, kHdr);
  // Right: screen 4; kept with the mouse on Keep.
  choose({SDL_SCANCODE_RIGHT, kDellRight, 4}, "choice 4");
  S_.push_back(wait(4));
  run([this, &P] {
    float x = 0, y = 0;
    const bool found = ui_->target(9, 0, x, y);
    if (found) ui_->mouse_down(x, y, SDL_BUTTON_LEFT);
    P.check("mouse finds Keep", found, found ? "clicked Keep on the panel" : "Keep NOT drawn as a target");
  });
  answered("kept with the mouse", true, 0);
  // Left: back to screen 3, kept: the rest is on the 150% screen.
  choose({SDL_SCANCODE_LEFT, kHdr, 3}, "choice 3 again");
  S_.push_back(key(SDL_SCANCODE_RETURN));
  answered("kept again", true, 0);

  // Every window mode on the screen chosen, and F11 and Alt+Enter keep to it.
  select_row(S::kWindowMode);
  const SDL_Rect hdr_usable{2560, 0, 3840, 2160 - 48};
  auto expect_mode = [&, set_mark](std::function<void()> press, WindowMode mode, const char *what) {
    set_mark();
    run(press);
    S_.push_back(wait(8));
    S_.push_back([this, &P, mode, what, hdr_usable, asks_since, asks_text] {
      const auto asks = asks_since();
      bool ok = asks.size() == 1 && asks[0].display == kHdr && asks[0].number == 3 && asks[0].mode == mode &&
                !ui_->asking_screen();
      if (ok && mode == WindowMode::kWindowed) {
        // Centred on the screen's usable area, at a size that fits it.
        const SDL_Rect &r = asks[0].rect;
        ok = r.w > 0 && r.h > 0 && r.x >= hdr_usable.x && r.y >= hdr_usable.y &&
             r.x + r.w <= hdr_usable.x + hdr_usable.w && r.y + r.h <= hdr_usable.y + hdr_usable.h &&
             std::abs((r.x - hdr_usable.x) - (hdr_usable.x + hdr_usable.w - r.x - r.w)) <= 1 &&
             std::abs((r.y - hdr_usable.y) - (hdr_usable.y + hdr_usable.h - r.y - r.h)) <= 1;
      } else if (ok && mode == WindowMode::kExclusive) {
        ok = asks[0].mode_w == 3840 && asks[0].mode_h == 2160 && std::abs(asks[0].refresh - 60) < 0.5f;
      } else if (ok) {
        ok = asks[0].rect.x == 2560 && asks[0].rect.w == 3840 && asks[0].rect.h == 2160;
      }
      P.check(what, ok, asks_text(asks));
      return true;
    });
  };
  auto press_key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
    };
  };
  expect_mode(press_key(SDL_SCANCODE_LEFT), WindowMode::kWindowed, "Window on screen 3");
  expect_mode(press_key(SDL_SCANCODE_LEFT), WindowMode::kExclusive, "Exclusive on screen 3");
  expect_mode([this] { push_key_mod(window_, SDL_SCANCODE_F11, SDL_KMOD_NONE); }, WindowMode::kWindowed,
              "F11 to a window on screen 3");
  expect_mode([this] { push_key_mod(window_, SDL_SCANCODE_RETURN, SDL_KMOD_LALT); }, WindowMode::kExclusive,
              "Alt+Enter back to exclusive on screen 3");
  expect_mode(press_key(SDL_SCANCODE_LEFT), WindowMode::kBorderless, "Borderless on screen 3");
  expect_mode([this] { push_key_mod(window_, SDL_SCANCODE_F11, SDL_KMOD_NONE); }, WindowMode::kWindowed,
              "F11 to a window on screen 3 again");
  expect_mode([this] { push_key_mod(window_, SDL_SCANCODE_F11, SDL_KMOD_NONE); }, WindowMode::kBorderless,
              "F11 back to borderless on screen 3");

  // Automatic: from screen 3 left to 2 and 1, each kept, then Automatic: nothing moves, the next start opens where the
  // system puts it; F11 there is asked for where the system puts it.
  select_row(S::kScreenPick);
  choose({SDL_SCANCODE_LEFT, kUltragear, 2}, "choice 2 on the way");
  S_.push_back(key(SDL_SCANCODE_RETURN));
  answered("kept 2", true, 0);
  choose({SDL_SCANCODE_LEFT, kDellLeft, 1}, "choice 1 on the way");
  S_.push_back(key(SDL_SCANCODE_RETURN));
  answered("kept 1", true, 0);
  set_mark();
  S_.push_back(key(SDL_SCANCODE_LEFT));
  S_.push_back(wait(8));
  run([this, &P, asks_since, asks_text, on_disk] {
    const auto asks = asks_since();
    P.check("Automatic", settings_.screen.automatic && on_disk().automatic && asks.empty() && !ui_->asking_screen() &&
                             ui_->row_value(S::kScreenPick) == "Automatic",
            "the row says \"" + ui_->row_value(S::kScreenPick) + "\", asked for: " + asks_text(asks));
  });
  set_mark();
  run([this] { push_key_mod(window_, SDL_SCANCODE_F11, SDL_KMOD_NONE); });
  S_.push_back(wait(6));
  run([this] { push_key_mod(window_, SDL_SCANCODE_F11, SDL_KMOD_NONE); });
  S_.push_back(wait(6));
  run([this, &P, asks_since, asks_text] {
    const auto asks = asks_since();
    P.check("F11 with Automatic",
            asks.size() == 2 && asks[0].display == 0 && asks[0].mode == WindowMode::kWindowed && asks[1].display == 0 &&
                asks[1].mode == WindowMode::kBorderless,
            asks_text(asks));
  });
  // Screen 4 (DELL P2419H at 6400,0) for the credit: left from Automatic, round to the last, kept. (Screen 1, where
  // Automatic left the game, would move nothing and ask nothing.)
  choose({SDL_SCANCODE_LEFT, kDellRight, 4}, "choice 4 for the credit");
  S_.push_back(key(SDL_SCANCODE_RETURN));
  answered("kept 4 for the credit", true, 0);

  // A credit on screen 4, which is pulled out: the game stays, paused, on the main screen; nothing lost.
  struct Credit {
    uint64_t coin = 0, frame = 0;
    uint32_t ram = 0;
    const ibara::Machine *machine = nullptr;
  };
  auto credit = std::make_shared<Credit>();
  run([this] { ui_->open(Page::kTitle); });
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    const int at = ui_->selection(Page::kTitle);
    if (at == 0) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_UP, true);
      push_key(window_, SDL_SCANCODE_UP, false);
    }
    return st_->stage_frames > 120;
  });
  S_.push_back(key(SDL_SCANCODE_RETURN));  // Play
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 120; });
  run([this, credit] { credit->coin = machine_ ? machine_->frame() + 1 : 0; });
  S_.push_back([this, credit] {
    if (mode_ != Mode::kGame || !machine_) return true;
    const uint64_t since = machine_->frame() + 1 - credit->coin;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      input_.press(button, long_play_held(button, since));
    }
    return since > 420;
  });
  set_mark();  // before the event: it is handled in the same loop as it is pushed
  run([this, credit] {
    // Pulled out while the game is on it.
    credit->frame = machine_ ? machine_->frame() : 0;
    credit->ram = machine_ ? machine_->ram_crc() : 0;
    credit->machine = machine_.get();
    g_probe.screens.set.erase(std::remove_if(g_probe.screens.set.begin(), g_probe.screens.set.end(),
                                             [](const ScreenInfo &x) { return x.id == kDellRight; }),
                              g_probe.screens.set.end());
    push_display(SDL_EVENT_DISPLAY_REMOVED, kDellRight);
  });
  S_.push_back(wait(30));
  run([this, &P, credit, mark, asks_since, asks_text, on_disk] {
    input_.release_forced();
    const auto asks = asks_since();
    const ScreenChoice disk = on_disk();
    const bool paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
    const bool same = machine_.get() == credit->machine && machine_ && machine_->frame() == credit->frame &&
                      machine_->ram_crc() == credit->ram && rec_.credit;
    const bool moved = asks.size() == 1 && asks[0].display == kUltragear && asks[0].why == "unplugged";
    const bool choice_kept = !disk.automatic && disk.name == "DELL P2419H" && disk.x == 6400 &&
                             settings_.screen == disk;
    // The other DELL P2419H, still connected, is not taken for it.
    const std::string row = ui_->row_value(S::kScreenPick);
    const bool row_missing = row == "DELL P2419H (not connected)";
    P.check("the twin left is not it", row_missing && find_screen(settings_.screen, screens_) < 0,
            "with screen 1 (DELL P2419H at -1920,0) still connected, the row says \"" + row + "\"");
    P.check("unplugged during a credit", paused && same && moved && choice_kept && !note_.empty(),
            std::string(paused ? "paused" : "NOT paused") + "; " +
                (same ? "the board stood still with its credit (frame " + std::to_string(credit->frame) + ")"
                      : "the board or its credit CHANGED") +
                "; asked for: " + asks_text(asks) + "; the choice " + (choice_kept ? "kept" : "NOT kept") +
                "; the note says \"" + note_ + "\"");
    // Plugged in again: nothing moves until the next start or choice.
    *mark = window_asks_.size();
    g_probe.screens.set = four_screens();
    push_display(SDL_EVENT_DISPLAY_ADDED, kDellRight);
  });
  S_.push_back(wait(10));
  run([this, &P, asks_since, asks_text] {
    const auto asks = asks_since();
    P.check("plugged in again", asks.empty() && screen_on_ == kUltragear && screens_.size() == 4,
            "asked for: " + asks_text(asks) + "; the game stays on " + screen_shown(screen_on_));
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // Resume
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 60; });
  S_.push_back(wait(60));
  run([this, &P, credit, mark] {
    const bool on = mode_ == Mode::kGame && machine_.get() == credit->machine && machine_->frame() > credit->frame + 30 &&
                    rec_.credit;
    P.check("the credit goes on", on,
            "resumed: frame " + std::to_string(machine_ ? machine_->frame() : 0) + " after " +
                std::to_string(credit->frame) + ", the same board and credit");
    // The screen it is on changes its size and scale.
    for (ScreenInfo &s : g_probe.screens.set)
      if (s.id == kUltragear) {
        s.bounds = {0, 0, 1920, 1080};
        s.usable = {0, 0, 1920, 1032};
        s.mode_w = 1920;
        s.mode_h = 1080;
        s.scale = 1.25f;
      }
    *mark = window_asks_.size();
    push_display(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED, kUltragear);
  });
  S_.push_back(wait(10));
  run([this, &P, credit, mark, asks_since, asks_text] {
    const auto asks = asks_since();
    const bool asked = asks.size() == 1 && asks[0].display == kUltragear && asks[0].why == "resized" &&
                       asks[0].rect.w == 1920 && asks[0].rect.h == 1080;
    // The picture as drawn after it: the game, upright, where the layout puts it (and not the same turned over).
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = mode_ == Mode::kGame && game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const float up = read ? picture_error(rgb, w, f, 0) : 1e9f, over = read ? picture_error(rgb, w, f, 180) : 0;
    char e[64];
    std::snprintf(e, sizeof e, "%.1f (turned over: %.1f)", up, over);
    P.check("size and scale changed", asked && read && up < 6 && up * 3 < over,
            "asked for: " + asks_text(asks) + "; the picture after it differs from the board's by " + e);
    // Automatic now (the default), the game on screen 2, the main one; it is pulled out and 3 becomes the main one.
    // Afterwards the system names a screen that is left as the window's, so only what it was on before tells.
    settings_.screen = ScreenChoice{};
    apply_window("choice");
    credit->frame = machine_ ? machine_->frame() : 0;
    credit->ram = machine_ ? machine_->ram_crc() : 0;
    *mark = window_asks_.size();
    g_probe.screens.set.erase(std::remove_if(g_probe.screens.set.begin(), g_probe.screens.set.end(),
                                             [](const ScreenInfo &x) { return x.id == kUltragear; }),
                              g_probe.screens.set.end());
    for (ScreenInfo &s : g_probe.screens.set) s.primary = s.id == kHdr;
    push_display(SDL_EVENT_DISPLAY_REMOVED, kUltragear);
  });
  S_.push_back(wait(30));
  run([this, &P, credit, asks_since, asks_text] {
    const auto asks = asks_since();
    const bool paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
    const bool same = machine_.get() == credit->machine && machine_ && machine_->frame() == credit->frame &&
                      machine_->ram_crc() == credit->ram && rec_.credit;
    const bool moved = asks.size() == 1 && asks[0].display == kHdr && asks[0].why == "unplugged";
    const bool still_auto = settings_.screen.automatic && screen_on_ == 0;
    P.check("unplugged with Automatic", paused && same && moved && still_auto && !note_.empty(),
            std::string(paused ? "paused" : "NOT paused") + "; " +
                (same ? "the board stood still with its credit (frame " + std::to_string(credit->frame) + ")"
                      : "the board or its credit CHANGED") +
                "; asked for: " + asks_text(asks) + "; the choice " + (still_auto ? "still Automatic" : "CHANGED") +
                "; the note says \"" + note_ + "\"");
    quit_ = true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct ScreenSteps;
}  // namespace

template <>
void App::group_steps<ScreenSteps>() {
  add_screen_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p == kScreenSelftestPhase || p == kScreenMissingSelftestPhase; },
    &App::group_steps<ScreenSteps>);
[[maybe_unused]] const bool kScreenPickerGroup = selftest_group("screen-picker", 380, [](SelftestRun &r) {
  screen_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
