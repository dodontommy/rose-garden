// The handheld's self-test (the group `handheld`): the program on a 1280 x 800 screen, full screen, with a pad and
// nothing else, as on a Steam Deck.
//   handheld-pages   every page, dialog, message screen and first-run step at 1280 x 800 in English and Japanese, a pad
//                    in use, each entry selected in turn, every line of words measured (copy_fits): none off the screen,
//                    out of its panel or into another; no capitals under 12 pixels high; no help line naming a key of the
//                    keyboard. Pictures in handheld-pages/. (The Museum, the rank's story and the replay bar need a
//                    catalogue, a told credit or a replay playing: their groups picture and measure them at 1280 x 800.)
//   handheld-walk            the menus walked with the self-test's pad alone (no key, no click): each entry of the title
//                            menu reached with the d-pad, opened with A, its tabs turned with RB and LB, and left with B
//                            back to the title menu; Settings' six tabs one after another and a volume changed and put
//                            back; a replay board code's letter picked with the d-pad and taken out with X; a challenge
//                            made from Practice (X), its name given a letter with the pad's wheel and kept with A; play
//                            begun with A, the pause menu opened with Guide and by holding Start, left with B, and Quit to
//                            menu chosen from it. Every help line meanwhile the pad's.
//   handheld-first-run       a first start (no settings yet) on a 1280 x 800 screen: the program set for it before the
//                            guide (full screen, Fit, the gadgets compact) and kept in settings.toml, the hints the pad's,
//                            the welcome saying what was set (drawn); the guide walked to its end with the pad's A, the
//                            title menu after it, the choices still kept. Picture handheld-first-run.png.
//   handheld-first-run-deck  the same on a 1920 x 1080 screen with SteamDeck=1 in the environment, as Steam sets it on a
//                            Deck (an external screen on its dock). Picture handheld-first-run-deck.png.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "selftest_parts.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

constexpr int kHandheldPhase = 130;  // the launcher page's start is 120
constexpr int kFirstPhase = 132, kDeckPhase = 133;  // handheld-resume's is 131
constexpr SDL_Point kDeck{1280, 800};

}  // namespace

namespace {
struct HandheldSteps;
struct HandheldFirstSteps;
}  // namespace

template <>
void App::group_steps<HandheldSteps>() {
  auto &S_ = st_->script;
  test_canvas_ = kDeck;  // the handheld's screen from the first picture on
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto art_ready = [this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };
  S_.push_back(art_ready);
  S_.push_back(wait(30));

  // handheld-pages: every page at 1280 x 800, a pad in use.
  S_.push_back([=, this] {
    ui_->set_device(Device::kPad);
    ui_->set_small_screen(true);  // the welcome as a first start on this screen shows it
    st_->every_page = true;
    st_->least_cap = kLeastCap;
    st_->pad_words = true;
    std::string note;
    const bool ok = copy_fits("handheld-pages.png", note, "handheld-pages");
    st_->every_page = false;
    st_->least_cap = 0;
    st_->pad_words = false;
    ui_->set_small_screen(false);
    step("handheld-pages", ok && canvas_w_ == kDeck.x && canvas_h_ == kDeck.y, "handheld-pages.png",
         "on a 1280 x 800 screen, a pad in use: " + note + " (the Museum, the rank's story and the replay bar, which need a catalogue, a told credit or a replay playing, are pictured at 1280 x 800 by museum-screen, rank-screen and replay-screen)");
    return true;
  });

  // handheld-walk: the menus with the pad alone.
  struct Walk {
    std::string note;
    bool ok = true;
    int target = 0, entries = 0, tab0 = 0, vol0 = 0;
    size_t len0 = 0;
    std::string code0;  // the board's code before the wheel
    Page opened = Page::kTitle;
    std::vector<std::pair<int, Page>> pages;  // the title's entries and the page each opened
    void add(bool good, const std::string &s) {
      ok = ok && good;
      note += (note.empty() ? "" : "; ") + s;
    }
  };
  auto w = std::make_shared<Walk>();
  // A button of the pad: held three loops, let go, and given eight more.
  auto press = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(8));
  };
  // The title menu's selection moved with the d-pad to `w->target`: a press a time (held three loops, let go three).
  auto to_target = [&](std::function<int()> sel, std::function<int()> want) {
    S_.push_back([this, sel, want] {
      const int s = sel(), t = want();
      const SDL_GamepadButton b = t > s ? SDL_GAMEPAD_BUTTON_DPAD_DOWN : SDL_GAMEPAD_BUTTON_DPAD_UP;
      const uint64_t f = st_->stage_frames % 6;
      if (f == 0) {
        if (s == t || st_->stage_frames >= 240) return true;
        if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      } else if (f == 3 && st_->pad) {
        SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
        SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_UP, false);
      }
      return false;
    });
    S_.push_back(wait(6));
  };
  auto to_title = [&] {
    // B until the title menu shows (a page under a page needs it more than once), at most six.
    for (int i = 0; i < 6; ++i) {
      S_.push_back([this] {
        if (ui_->page() == Page::kTitle && mode_ == Mode::kMenu) return true;
        if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_EAST, true);
        if (st_->stage_frames < 3) return false;
        if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_EAST, false);
        return true;
      });
      S_.push_back(wait(10));
    }
  };
  auto tab_of = [this](Page p) {
    switch (p) {
      case Page::kSettings: return ui_->tab();
      case Page::kControls: return ui_->controls_tab();
      case Page::kPractice: return ui_->practice_tab();
      case Page::kReplays:
      case Page::kBoard: return ui_->page() == Page::kBoard ? ui_->board_tab() + 1 : 0;
      case Page::kMuseum:
      case Page::kRecords: return ui_->collection_tab();
      default: return -1;
    }
  };
  S_.push_back([=, this] {
    ui_->open(Page::kTitle);  // from where the pictures left it
    ui_->set_selection(Page::kTitle, 0);
    st_->pad_hints = true;
    w->entries = ui_->entries(Page::kTitle);
    return true;
  });
  S_.push_back(wait(30));
  // Each entry but Play (walked last, with play) and Quit: reached, opened, its tabs turned, left.
  for (int i = 1; i <= 9; ++i) {
    S_.push_back([=, this] {
      w->target = i < w->entries - 1 ? i : 0;
      return true;
    });
    to_target([this] { return ui_->selection(Page::kTitle); }, [w] { return w->target; });
    S_.push_back([=, this] {
      if (w->target != i) return true;  // no such entry
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
      return true;
    });
    S_.push_back([=, this] { return w->target != i || ui_->page() != Page::kTitle || st_->stage_frames >= 60; });
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      if (w->target != i) return true;
      w->opened = ui_->page();
      w->tab0 = tab_of(w->opened);
      return true;
    });
    press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    S_.push_back([=, this] {
      if (w->target != i) return true;
      const int t = tab_of(w->opened);
      if (w->tab0 >= 0 && t == w->tab0) w->add(false, "entry " + std::to_string(i) + ": RB did NOT turn its tab");
      return true;
    });
    press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    to_title();
    S_.push_back([=, this] {
      if (w->target != i) return true;
      const bool reached = w->opened != Page::kTitle;
      const bool left = ui_->page() == Page::kTitle && ui_->selection(Page::kTitle) == i;
      w->pages.push_back({i, w->opened});
      if (!reached || !left)
        w->add(false, "entry " + std::to_string(i) + (reached ? " opened" : " did NOT open") +
                          (left ? ", B back to it" : ", B did NOT lead back to it on the title menu"));
      return true;
    });
  }
  // The page an entry opened, by the walk above: its index on the title menu (-1: none).
  auto entry_of = [w](Page p) {
    for (const auto &[i, page] : w->pages)
      if (page == p) return i;
    return -1;
  };
  auto open_entry = [&](Page p) {
    S_.push_back([=] {
      w->target = entry_of(p);
      return true;
    });
    to_target([this] { return ui_->selection(Page::kTitle); }, [w] { return std::max(0, w->target); });
    S_.push_back([=, this] {
      if (w->target < 0) return true;
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
      return true;
    });
    S_.push_back([=, this] { return w->target < 0 || ui_->page() == p || st_->stage_frames >= 60; });
    S_.push_back(wait(20));
  };

  // Settings: its six tabs with RB, the master volume up and back.
  open_entry(Page::kSettings);
  S_.push_back([=, this] {
    w->tab0 = ui_->tab();
    return true;
  });
  // The tabs wrap round: five turns of RB, each to the next (the sixth after the last is the first).
  S_.push_back([=, this] {
    w->tab0 = ui_->tab();
    w->len0 = 0;
    return true;
  });
  for (int t = 0; t < 5; ++t) {
    press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    S_.push_back([=, this] {
      w->len0 += ui_->tab() == (w->tab0 + t + 1) % 6;
      return true;
    });
  }
  S_.push_back([=, this] {
    w->add(ui_->page() == Page::kSettings && w->len0 == 5,
           ui_->page() == Page::kSettings ? "Settings: " + std::to_string(w->len0) + " of 5 turns of RB each to the next tab"
                                          : "Settings NOT opened");
    return true;
  });
  // To Sound (tab 1) with LB, and up to its first row, the master volume.
  S_.push_back([this] {
    const uint64_t f = st_->stage_frames % 12;
    if (f == 0) {
      if (ui_->tab() == 1 || st_->stage_frames >= 12 * 8) return true;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    } else if (f == 3 && st_->pad) {
      SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
    }
    return false;
  });
  S_.push_back(wait(6));
  to_target([this] { return ui_->selection(Page::kSettings); }, [] { return 0; });
  S_.push_back([=, this] {
    w->vol0 = settings_.master_volume;
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  S_.push_back([=, this] {
    w->len0 = static_cast<size_t>(std::max(0, settings_.master_volume));
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
  S_.push_back([=, this] {
    const bool changed = ui_->tab() == 1 && static_cast<int>(w->len0) != w->vol0 && settings_.master_volume == w->vol0;
    w->add(changed, changed ? "Sound: the d-pad changed the master volume and put it back"
                            : "Sound: the d-pad did NOT change the master volume and put it back (tab " +
                                  std::to_string(ui_->tab()) + ", " + std::to_string(w->vol0) + " -> " +
                                  std::to_string(w->len0) + " -> " + std::to_string(settings_.master_volume) + ")");
    return true;
  });
  to_title();

  // Shared runs: a code's letter with the wheel, taken out with X.
  open_entry(Page::kReplays);
  press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  // (What was typed there before stays, the caret after it: the wheel's letter is added at the end.)
  S_.push_back([=, this] {
    w->code0 = ui_->board_typed_code();
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_DPAD_UP);
  S_.push_back([=, this] {
    w->len0 = ui_->board_typed_code().size();
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_WEST);
  S_.push_back([=, this] {
    const bool typed = ui_->board_tab() == 2 && w->len0 == w->code0.size() + 1 && ui_->board_typed_code() == w->code0;
    w->add(typed, typed ? "Shared runs: a code's letter picked with the d-pad, taken out with X"
                        : "Shared runs: the code NOT typed with the pad (tab " + std::to_string(ui_->board_tab()) + ", \"" +
                              w->code0 + "\", then " + std::to_string(w->len0) + " letters, then \"" +
                              ui_->board_typed_code() + "\")");
    return true;
  });
  to_title();

  // Practice: a challenge made (X), its name given a letter with the wheel and kept.
  open_entry(Page::kPractice);
  for (int t = 0; t < 2; ++t) press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // From a stage
  press(SDL_GAMEPAD_BUTTON_WEST);
  S_.push_back([this] { return ui_->page() == Page::kChallengeMake || st_->stage_frames >= 30; });
  for (int t = 0; t < 12; ++t) press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // to Save, the last
  press(SDL_GAMEPAD_BUTTON_DPAD_UP);
  press(SDL_GAMEPAD_BUTTON_DPAD_UP);  // the name
  press(SDL_GAMEPAD_BUTTON_SOUTH);
  S_.push_back([=, this] {
    w->len0 = ui_->challenge_draft().name.size();
    w->vol0 = ui_->typing();
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_DPAD_UP);  // a letter added at the end
  press(SDL_GAMEPAD_BUTTON_DPAD_UP);  // and turned on
  S_.push_back([=, this] {
    const std::string &n = ui_->challenge_draft().name;
    const bool grew = n.size() == w->len0 + 1 && n.back() == 'B';
    w->add(ui_->page() == Page::kChallengeMake && w->vol0 == 1 && grew,
           ui_->page() != Page::kChallengeMake ? "Practice: X did NOT open the challenge's making"
           : w->vol0 != 1                      ? "the challenge's name NOT being typed after A"
           : grew ? "Practice: a challenge made with X, its name given a letter with the pad's wheel (\"" + n + "\")"
                  : "the pad's wheel did NOT add a letter to the name (\"" + n + "\")");
    w->len0 = n.size();
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_WEST);  // X takes it out
  press(SDL_GAMEPAD_BUTTON_SOUTH);  // A keeps the name
  S_.push_back([=, this] {
    const bool kept = ui_->typing() == 0 && ui_->challenge_draft().name.size() + 1 == w->len0;
    w->add(kept, kept ? "X took the letter out, A kept the name" : "X and A did NOT end the typing as they should");
    return true;
  });
  to_title();

  // Play: A, the pause menu with Guide and by holding Start, B back to play, Quit to menu from the pause menu.
  S_.push_back([=] {
    w->target = 0;
    return true;
  });
  to_target([this] { return ui_->selection(Page::kTitle); }, [] { return 0; });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  press(SDL_GAMEPAD_BUTTON_SOUTH);
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames >= 120; });
  S_.push_back(wait(30));
  S_.push_back([=, this] {
    w->vol0 = mode_ == Mode::kGame;
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_GUIDE);
  S_.push_back([=, this] {
    w->len0 = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
    return true;
  });
  press(SDL_GAMEPAD_BUTTON_EAST);
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames >= 30; });
  S_.push_back(wait(10));
  S_.push_back([this] {  // Start held a second and more (the self-test's clock: 60 loops a second)
    if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_START, true);
    if (st_->stage_frames < 80 && !(mode_ == Mode::kMenu && ui_->page() == Page::kPause)) return false;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_START, false);
    return true;
  });
  S_.push_back(wait(10));
  S_.push_back([=, this] {
    const bool held = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
    w->add(w->vol0 && w->len0 && held, std::string(w->vol0 ? "Play with A" : "Play NOT begun with A") +
                                           (w->len0 ? ", the pause menu with Guide and B back to play" : ", Guide did NOT pause") +
                                           (held ? ", and with Start held" : ", Start held did NOT pause"));
    return true;
  });
  to_target([this] { return ui_->selection(Page::kPause); }, [this] { return ui_->entries(Page::kPause) - 1; });
  press(SDL_GAMEPAD_BUTTON_SOUTH);
  S_.push_back([this] {
    if (ui_->page() == Page::kTitle && mode_ == Mode::kMenu) return true;
    if (st_->stage_frames % 20 == 10 && st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    if (st_->stage_frames % 20 == 14 && st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    return st_->stage_frames >= 200;
  });
  S_.push_back([=, this] {
    const bool out = ui_->page() == Page::kTitle && mode_ == Mode::kMenu;
    w->add(out, out ? "Quit to menu from the pause menu with A" : "Quit to menu NOT reached with the pad");
    std::string reached;
    for (const auto &[i, page] : w->pages) reached += (reached.empty() ? "" : ", ") + std::to_string(i);
    w->add(w->pages.size() + 2 >= static_cast<size_t>(w->entries),
           std::to_string(w->pages.size()) + " of the title menu's " + std::to_string(w->entries) +
               " entries opened and left with the pad (" + reached + "; Play walked last, Quit not pressed)");
    w->add(ui_->pad_in_use(), ui_->pad_in_use() ? "the hints the pad's throughout" : "the hints NOT the pad's");
    step("handheld-walk", w->ok, "", "with the self-test's pad alone: " + w->note);
    return true;
  });

  S_.push_back(wait(4));
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

// A first start on a handheld's screen: the program set for it, the guide walked with the pad.
template <>
void App::group_steps<HandheldFirstSteps>() {
  auto &S_ = st_->script;
  const bool deck = opt_.selftest_phase == kDeckPhase;
  const std::string name = deck ? "handheld-first-run-deck" : "handheld-first-run";
  test_canvas_ = deck ? SDL_Point{1920, 1080} : kDeck;
  st_->pad_hints = true;
  // As Steam sets it on a Deck, read by App::suit_small_screen after this.
  if (deck) SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "SteamDeck", "1", true);
  struct Probe {
    std::string note;
    bool ok = true;
    void add(bool good, const std::string &s) {
      ok = ok && good;
      note += (note.empty() ? "" : "; ") + s;
    }
  };
  auto g = std::make_shared<Probe>();
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return ui_->page() == Page::kWelcome || st_->stage_frames >= 300; });
  S_.push_back(wait(60));  // the page settled
  S_.push_back([=, this] {
    const Settings disk = selftest_parts::settings_on_disk(opt_.data);
    const bool set = settings_.window != WindowMode::kWindowed && settings_.scaling == Scaling::kFit &&
                     settings_.gadget_layout == GadgetLayout::kCompact;
    const bool kept = disk.window == settings_.window && disk.scaling == Scaling::kFit &&
                      disk.gadget_layout == GadgetLayout::kCompact && !disk.first_run_done;
    g->add(ui_->page() == Page::kWelcome, ui_->page() == Page::kWelcome ? "the guide's welcome first" : "NOT the guide's welcome");
    g->add(set && kept, std::string(set ? "set for the screen (full screen, Fit, the gadgets compact)" : "NOT set for the screen") +
                            (kept ? ", kept in settings.toml" : ", NOT kept in settings.toml"));
    g->add(ui_->pad_in_use(), ui_->pad_in_use() ? "the hints the pad's" : "the hints NOT the pad's");
    // The welcome, drawn: its words of what was set among them.
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    const std::string said = tr(S::kWelcomeSmallScreen);
    bool drawn = false;
    for (const InkBox &b : log.boxes) drawn = drawn || (b.text.size() >= 8 && said.find(b.text) != std::string::npos);
    const std::vector<std::string> wrong = selftest::ink_problems(log.boxes, canvas_w_, canvas_h_);
    log.boxes.clear();
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool shot = read_canvas(rgb, w, h) && write_png(st_->out / (name + ".png"), rgb, w, h);
    present();
    g->add(drawn && wrong.empty() && shot,
           std::string(drawn ? "the welcome says what was set" : "the welcome does NOT say what was set") +
               (wrong.empty() ? ", its words clear of each other" : ", its words: " + wrong.front()) + (shot ? "" : " (NO picture)"));
    return true;
  });
  // The guide to its end with the pad's A alone.
  auto in_guide = [this] {
    const Page p = ui_->page();
    return mode_ == Mode::kMenu && (p == Page::kWelcome || p == Page::kRomCheck || p == Page::kScreenChoice ||
                                    p == Page::kOrientation || p == Page::kControlsIntro);
  };
  for (int i = 0; i < 6; ++i) {
    // A held three loops and let go, while the guide shows (the title menu after it takes no A).
    S_.push_back([this, in_guide] {
      if (!in_guide()) return true;
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
      return true;
    });
    S_.push_back(wait(24));
  }
  S_.push_back([this] { return settings_.first_run_done || st_->stage_frames >= 120; });
  S_.push_back(wait(10));
  S_.push_back([=, this] {
    const Settings disk = selftest_parts::settings_on_disk(opt_.data);
    const bool done = disk.first_run_done && ui_->page() == Page::kTitle;
    const bool kept = disk.gadget_layout == GadgetLayout::kCompact && disk.scaling == Scaling::kFit;
    g->add(done && kept, std::string(done ? "the guide walked to its end with A, the title menu after it"
                                          : "the guide NOT walked to its end with A") +
                             (kept ? ", the choices still kept" : ", the choices NOT kept"));
    st_->log->steps.push_back({name, g->ok, name + ".png",
                               std::string(deck ? "a first start, 1920 x 1080, SteamDeck=1: " : "a first start on a 1280 x 800 screen: ") + g->note});
    if (deck) SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "SteamDeck");
    return true;
  });
  S_.push_back(wait(4));
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

namespace {

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return p == kHandheldPhase; }, &App::group_steps<HandheldSteps>);
[[maybe_unused]] const bool kFirstSteps =
    selftest_steps([](int p) { return p == kFirstPhase || p == kDeckPhase; }, &App::group_steps<HandheldFirstSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("handheld", 500, [](SelftestRun &r) {
  r.guided_start(kHandheldPhase, "selftest-handheld");
  // First starts: no settings yet, the art at hand.
  r.start(kFirstPhase, r.with_art_from(r.art, "selftest-handheld-first"), true);
  r.start(kDeckPhase, r.with_art_from(r.art, "selftest-handheld-deck"), true);
});

}  // namespace

}  // namespace rg
