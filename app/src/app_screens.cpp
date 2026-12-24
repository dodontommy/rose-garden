// The screen the game is on (Settings > Display > Screen, displays.h): the window put on the screen chosen in every
// window mode, the question after a move (kept, or back by itself after ten seconds), and screens that come, go or
// change while the program runs.
#include <algorithm>

#include "app.h"
#include "run_log.h"

namespace rg {
namespace {

const char *mode_name(WindowMode m) {
  return m == WindowMode::kWindowed ? "a window" : m == WindowMode::kExclusive ? "exclusive full screen" : "borderless full screen";
}

bool same_screens(const std::vector<ScreenInfo> &a, const std::vector<ScreenInfo> &b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const ScreenInfo &x = a[i], &y = b[i];
    if (x.id != y.id || x.name != y.name || x.bounds.x != y.bounds.x || x.bounds.y != y.bounds.y ||
        x.bounds.w != y.bounds.w || x.bounds.h != y.bounds.h || x.mode_w != y.mode_w || x.mode_h != y.mode_h ||
        x.scale != y.scale || x.refresh != y.refresh || x.density != y.density)
      return false;
  }
  return true;
}

}  // namespace

bool App::refresh_screens() {
  if (!screen_list_) return false;
  std::vector<ScreenInfo> now = numbered_screens(*screen_list_);
  const bool changed = !same_screens(now, screens_);
  screens_ = std::move(now);
  return changed;
}

int App::screen_index(SDL_DisplayID id) const {
  if (!id) return -1;
  for (size_t i = 0; i < screens_.size(); ++i)
    if (screens_[i].id == id) return static_cast<int>(i);
  return -1;
}

std::string App::screen_shown(SDL_DisplayID id) const {
  const int i = screen_index(id);
  return i >= 0 ? screen_label(i + 1, screens_[static_cast<size_t>(i)]) : std::string(tr(S::kScreenAuto));
}

SDL_DisplayID App::window_display() const {
  if (screen_on_) return screen_on_;
  if (!selftest_mode() && window_) {
    if (const SDL_DisplayID d = SDL_GetDisplayForWindow(window_)) return d;
  }
  // The self-test's window, never put anywhere: the screen it was last asked onto while that is connected; else, as
  // the system answers for a window whose screen is gone, one that is left (the main one).
  if (screen_index(asked_on_) >= 0) return asked_on_;
  for (const ScreenInfo &s : screens_)
    if (s.primary) return s.id;
  return screens_.empty() ? 0 : screens_.front().id;
}

void App::apply_window(const char *why) {
  if (!window_ || !renderer_) return;
  if (!selftest_mode()) {
    const int vsync = settings_.vsync ? 1 : 0;
    if (vsync != vsync_) {
      if (!SDL_SetRenderVSync(renderer_, vsync))
        runlog::warn(std::string("cannot change vertical sync: ") + SDL_GetError());
      else
        runlog::line(std::string("vertical sync ") + (vsync ? "on" : "off"));
      vsync_ = vsync;
    }
  }
  if (settings_.fullscreen()) last_full_ = settings_.window;
  if (!screen_started_ || !(settings_.screen == screen_applied_)) {
    // The start's screen, or a new choice: the screen it names where it is connected; else (Automatic, or a screen
    // remembered that is not connected) the window stays where the system puts it.
    const bool first = !screen_started_;
    screen_started_ = true;
    const ScreenChoice before = screen_applied_;
    const SDL_DisplayID before_on = first ? 0 : window_display();
    const bool before_kept = screen_on_ != 0;
    screen_applied_ = settings_.screen;
    const int i = find_screen(settings_.screen, screens_);
    const std::string chosen =
        settings_.screen.automatic ? std::string("Automatic")
        : i >= 0 ? screen_log(i + 1, screens_[static_cast<size_t>(i)])
                 : "\"" + (settings_.screen.name.empty() ? std::string("unnamed") : settings_.screen.name) + "\", " +
                       std::to_string(settings_.screen.w) + " x " + std::to_string(settings_.screen.h) + " at " +
                       std::to_string(settings_.screen.x) + "," + std::to_string(settings_.screen.y) +
                       " (not connected)";
    if (i >= 0) {
      const SDL_DisplayID to = screens_[static_cast<size_t>(i)].id;
      screen_on_ = to;
      runlog::line("screen: chosen " + chosen + "; used " + chosen);
      gadget_dirty_ = true;
      if (!first && to != before_on) {
        // It may be switched off or out of sight: the player keeps it, or it goes back by itself. While it is asked,
        // the gadgets' own choice stands (they are beside the game while it shares their screen, gadget_target); only
        // a move that is kept makes it With the game (keep_screen).
        keep_ = {true, ui_now() + kKeepScreenSeconds, before, before_on, before_kept};
        if (ui_) ui_->ask_screen();
      } else if (!first && !keep_.on) {
        gadgets_follow_game(i);  // no question: the move stands as it is
      }
      put_window(to, first ? why : "choice");
      return;
    }
    screen_on_ = 0;
    const int main = screen_index(window_display());
    runlog::line("screen: chosen " + chosen + "; used " +
                 (first ? "where the system puts the window" +
                              (main >= 0 ? " (the main screen, " + screen_log(main + 1, screens_[static_cast<size_t>(main)]) + ")"
                                         : std::string())
                        : "the one the window is on" +
                              (main >= 0 ? " (" + screen_log(main + 1, screens_[static_cast<size_t>(main)]) + ")"
                                         : std::string())));
    if (first) {
      put_window(0, why);
      return;
    }
  }
  if (window_applied_ == static_cast<int>(settings_.window)) return;
  // A new window mode: on the screen the window is kept to (else where it is).
  put_window(screen_on_, why);
}

void App::put_window(SDL_DisplayID on, const char *why) {
  window_applied_ = static_cast<int>(settings_.window);
  if (!selftest_mode() && window_ && !fullscreen_) {
    int w = 0, h = 0;
    if (SDL_GetWindowSize(window_, &w, &h) && w > 0 && h > 0) window_size_ = {w, h};
  }
  const int i = screen_index(on);
  WindowAsk a;
  if (i >= 0) {
    a = plan_window(settings_.window, screens_[static_cast<size_t>(i)], i + 1, window_size_);
  } else {
    a.mode = settings_.window;
    a.rect = {0, 0, window_size_.x, window_size_.y};
  }
  a.why = why;
  if (window_asks_.size() >= 256) window_asks_.erase(window_asks_.begin());
  window_asks_.push_back(a);
  std::string where = i >= 0 ? "screen " + screen_log(i + 1, screens_[static_cast<size_t>(i)]) : "the screen the system chooses";
  if (a.mode == WindowMode::kWindowed && i >= 0)
    where += ", " + std::to_string(a.rect.w) + " x " + std::to_string(a.rect.h) + " at " + std::to_string(a.rect.x) +
             "," + std::to_string(a.rect.y);
  runlog::line(std::string("window: ") + mode_name(a.mode) + " on " + where + " (" + why + ")");
  if (a.display) asked_on_ = a.display;
  if (a.mode == WindowMode::kWindowed && i >= 0) window_size_ = {a.rect.w, a.rect.h};
  if (!selftest_mode()) place_window(a);
}

void App::place_window(const WindowAsk &a) {
  if (!window_) return;
  const bool full = a.mode != WindowMode::kWindowed;
  const SDL_DisplayID d = a.display;
  const bool was_full = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
  const bool elsewhere = d && SDL_GetDisplayForWindow(window_) != d;
  // Onto another screen, or into a window: out of full screen first, so the window moves as a window does.
  if (was_full && (elsewhere || (!full && d))) {
    SDL_SetWindowFullscreen(window_, false);
    SDL_SyncWindow(window_);
  }
  if (a.mode == WindowMode::kExclusive) {
    // Exclusive: the screen's own mode at its desktop size and refresh, owned by the program while it is shown. The
    // mode names its screen, so the window goes there with it.
    const SDL_DisplayID ed = d ? d : SDL_GetDisplayForWindow(window_);
    const SDL_DisplayMode *desk = ed ? SDL_GetDesktopDisplayMode(ed) : nullptr;
    SDL_DisplayMode m{};
    if (desk && SDL_GetClosestFullscreenDisplayMode(ed, desk->w, desk->h, desk->refresh_rate, true, &m)) {
      SDL_SetWindowFullscreenMode(window_, &m);
    } else {
      runlog::warn(std::string("no exclusive full-screen mode; borderless is used: ") + SDL_GetError());
      SDL_SetWindowFullscreenMode(window_, nullptr);
    }
  } else {
    SDL_SetWindowFullscreenMode(window_, nullptr);  // borderless: the desktop as it is
  }
  if (d) {
    if (a.mode == WindowMode::kWindowed) {
      // Centred on the screen's usable area, at a size that fits it. (Wayland lets no program place a window: there
      // it goes where the system puts it.)
      SDL_SetWindowSize(window_, a.rect.w, a.rect.h);
      SDL_SetWindowPosition(window_, a.rect.x, a.rect.y);
    } else {
      SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
    }
  }
  if (!SDL_SetWindowFullscreen(window_, full)) runlog::warn(std::string("cannot change the window: ") + SDL_GetError());
  SDL_SyncWindow(window_);
  fullscreen_ = full;
  if (fullscreen_ && mode_ == Mode::kGame)
    SDL_HideCursor();
  else
    SDL_ShowCursor();
  poke();
}

bool App::screens_changed() {
  const SDL_DisplayID resized = screen_resized_;
  screen_resized_ = 0;
  const bool changed = refresh_screens();
  gadget_dirty_ = true;  // the gadgets' screen may have changed, or gone (update_gadget_screen)
  const SDL_DisplayID on = window_display();
  if (keep_.on && screen_index(on) < 0) {
    keep_screen(false);  // the screen just chosen went: back to the one before, if it is still there
    return true;
  }
  // The screen it was on, gone: the one kept to (screen_on_), or with Automatic the one it was on before the events
  // (the system now names the nearest one left for it, so `on` alone would not tell).
  const SDL_DisplayID gone = on && screen_index(on) < 0                   ? on
                             : shown_on_ && screen_index(shown_on_) < 0 ? shown_on_
                                                                        : 0;
  if (gone && !screens_.empty()) {
    // The screen the game is on went: it goes on, on one that is left (the main one), until the next start or choice.
    // In play it pauses, so the player loses nothing while they look for it.
    const ScreenInfo *left = &screens_.front();
    for (const ScreenInfo &s : screens_)
      if (s.primary) left = &s;
    screen_on_ = settings_.screen.automatic ? 0 : left->id;
    const int n = screen_index(left->id);
    runlog::line("screen: the screen the game was on is disconnected; the game moves to " + screen_log(n + 1, *left));
    put_window(left->id, "unplugged");
    const std::string shown = screen_label(n + 1, *left);
    if (mode_ == Mode::kGame) {
      pause();
      show_note(format(tr(S::kScreenGonePaused), {shown}));
    } else {
      show_note(format(tr(S::kScreenGone), {shown}));
    }
    audio_.ui(UiSound::kBack);
    return true;
  }
  // Its size or scale changed: put again, so a full screen fills it and a window fits it (the picture is drawn at the
  // window's own size in pixels every frame).
  if (resized && resized == on && (screen_on_ || settings_.fullscreen())) {
    runlog::line("screen: " + screen_log(screen_index(on) + 1, screens_[static_cast<size_t>(screen_index(on))]) +
                 " changed its size or scale");
    put_window(on, "resized");
    return true;
  }
  return changed;  // the list the Display page shows
}

void App::gadgets_follow_game(int game_screen_index) {
  if (game_screen_index < 0 || settings_.gadget_screen.automatic) return;
  if (find_screen(settings_.gadget_screen, screens_) != game_screen_index) return;
  settings_.gadget_screen = ScreenChoice{};
  gadget_dirty_ = true;
  runlog::line("gadgets: the game moved onto their screen, so they go with the game");
  save_settings_now();
}

void App::keep_screen(bool keep, bool timed_out) {
  if (!keep_.on) return;
  const KeepScreen k = keep_;
  keep_ = KeepScreen{};
  if (ui_) ui_->end_screen_ask();
  gadget_dirty_ = true;  // the gadgets' window may open or close with the game's move (update_gadget_screen)
  if (keep) {
    runlog::line("screen: kept " + screen_shown(screen_on_));
    gadgets_follow_game(screen_index(screen_on_));
    save_settings_now();
    return;
  }
  // Back: the choice before, and the screen the window was on (if it is still there; else the main one).
  settings_.screen = k.before;
  screen_applied_ = k.before;
  SDL_DisplayID to = screen_index(k.before_on) >= 0 ? k.before_on : 0;
  for (size_t i = 0; i < screens_.size() && !to; ++i)
    if (screens_[i].primary) to = screens_[i].id;
  if (!to && !screens_.empty()) to = screens_.front().id;
  screen_on_ = k.before_kept && to == k.before_on ? to : 0;
  if (!screen_on_ && !k.before.automatic) {
    const int i = find_screen(k.before, screens_);
    if (i >= 0) screen_on_ = screens_[static_cast<size_t>(i)].id;
  }
  runlog::line(std::string("screen: ") + (timed_out ? "no answer in time" : "not kept") + "; back to " +
               (k.before.automatic ? "Automatic" : k.before.name));
  put_window(to, timed_out ? "no answer" : "back");
  save_settings_now();
  show_note(format(tr(S::kScreenBack), {screen_shown(to)}));
}

}  // namespace rg
