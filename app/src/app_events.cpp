// Input (app.h): SDL's events, the pads coming and going and held, and what the menus ask the program to do.
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app_parts.h"
#include "ink_log.h"
#include "log_info.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

namespace {

// The direction a pad is held in: d-pad or left stick past half its travel. -1 none, 0 up, 1 down, 2 left, 3 right.
int pad_direction(SDL_Gamepad *pad) {
  if (!pad) return -1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) return 0;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) return 1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) return 2;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) return 3;
  const int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  constexpr int kOn = 16384;
  if (std::abs(y) >= std::abs(x)) {
    if (y < -kOn) return 0;
    if (y > kOn) return 1;
  } else {
    if (x < -kOn) return 2;
    if (x > kOn) return 3;
  }
  return -1;
}

// Whether an event can change what is shown, so the menus draw for a moment after it (App::poke). Not: what the program
// does not use or show (a pad's raw joystick events, beside its gamepad ones; its sensors, touchpad and battery; a
// keyboard, mouse, pen, camera or sound device coming or going; the clipboard; the system's light or dark theme, which
// the menus do not follow), a pad it does not take up, nor a pad axis's motion short of passing half its travel (a
// menu's direction is read from the pads every loop, and pokes on its own). A stick that never rests quite still sends
// motion all the time: counted, it kept an idle menu drawing 60 times a second for as long as the pad was in.
bool event_shows(const SDL_Event &e, const Input &input) {
  // A screen's: App::screens_changed says whether it changed anything shown.
  if (e.type >= SDL_EVENT_DISPLAY_FIRST && e.type <= SDL_EVENT_DISPLAY_LAST) return false;
  switch (e.type) {
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: return input.axis_crosses(e);
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED: return input.takes(e.gdevice.which);
    case SDL_EVENT_JOYSTICK_AXIS_MOTION:
    case SDL_EVENT_JOYSTICK_BALL_MOTION:
    case SDL_EVENT_JOYSTICK_HAT_MOTION:
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
    case SDL_EVENT_JOYSTICK_ADDED:
    case SDL_EVENT_JOYSTICK_REMOVED:
    case SDL_EVENT_JOYSTICK_BATTERY_UPDATED:
    case SDL_EVENT_JOYSTICK_UPDATE_COMPLETE:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
    case SDL_EVENT_GAMEPAD_UPDATE_COMPLETE:
    case SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED:
    case SDL_EVENT_SENSOR_UPDATE:
    case SDL_EVENT_KEYBOARD_ADDED:
    case SDL_EVENT_KEYBOARD_REMOVED:
    case SDL_EVENT_MOUSE_ADDED:
    case SDL_EVENT_MOUSE_REMOVED:
    case SDL_EVENT_AUDIO_DEVICE_ADDED:
    case SDL_EVENT_AUDIO_DEVICE_REMOVED:
    case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
    case SDL_EVENT_CLIPBOARD_UPDATE:
    case SDL_EVENT_SYSTEM_THEME_CHANGED:
    case SDL_EVENT_PEN_PROXIMITY_IN:
    case SDL_EVENT_PEN_PROXIMITY_OUT:
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP:
    case SDL_EVENT_PEN_MOTION:
    case SDL_EVENT_PEN_AXIS:
    case SDL_EVENT_CAMERA_DEVICE_ADDED:
    case SDL_EVENT_CAMERA_DEVICE_REMOVED:
    case SDL_EVENT_CAMERA_DEVICE_APPROVED:
    case SDL_EVENT_CAMERA_DEVICE_DENIED:
    case SDL_EVENT_POLL_SENTINEL: return false;
    default: return true;
  }
}

}  // namespace

using namespace app_parts;

bool App::screenshot_key(const SDL_Event &e) const { return input_.presses(e, Sys::kScreenshot); }

void App::show_note(const std::string &text, float seconds, bool clip) {
  note_ = text;
  note_ns_ = SDL_GetTicksNS();
  note_for_ = seconds;
  note_clip_ = clip;
  poke("a note");
}

void App::pad_event(const SDL_Event &e) {
  // Pads coming and going while the program runs: a note says which player's pad it is; a player's pad pulled out
  // in play pauses the game, so the player is not left without one.
  if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
    const int player = input_.player_of_pad(e.gdevice.which);
    runlog::line("pad unplugged" + (player >= 0 ? ": player " + std::to_string(player + 1) + "'s" : std::string()));
    input_.handle(e);
    if (player < 0) return;
    const std::string who = std::to_string(player + 1);
    if (mode_ == Mode::kGame) {
      pause();
      show_note(fmt_one(tr(S::kPadLostPaused), who));
    } else {
      show_note(fmt_one(tr(S::kPadLost), who));
    }
    audio_.ui(UiSound::kBack);
    return;
  }
  input_.handle(e);
  const int player = input_.player_of_pad(e.gdevice.which);
  // A player's pad: the hints are its buttons until a key is pressed (a handheld's controls are a pad, there from the
  // start). The self-test's own pad, which every start has, leaves them the keyboard's unless a start asks.
  if (player >= 0 && (!selftest_mode() || (st_ && st_->pad_hints))) {
    const bool was = ui_->pad_in_use();
    ui_->pad_connected();
    if (mode_ == Mode::kMessage && was != ui_->pad_in_use() && message_make_) message_ = message_make_();
  }
  const char *name = SDL_GetGamepadNameForID(e.gdevice.which);
  const std::string shown = name && *name ? name : tr(S::kGamepad);
  runlog::line("pad plugged in: " + std::string(name && *name ? name : "a pad with no name") +
               (player >= 0 ? ", player " + std::to_string(player + 1) + "'s" : std::string(", no player's")));
  if (player >= 0)
    show_note(fmt_one(fmt_one(tr(S::kPadJoined), std::to_string(player + 1)).c_str(), shown));
  else if (input_.waiting_pads() > 0)
    show_note(fmt_one(tr(S::kPadExtra), shown));
}

void App::menu_event(const SDL_Event &e) {
  if (ui_->capturing()) {
    // The menu waits for a key or a pad input to bind: Esc, a pad's Guide button or a click lets it be (and B, on
    // the Display page's screenshot row, where it cannot be bound).
    bool pad = false;
    const std::string name = input_.pressed_name(e, pad);
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || (!pad && name == "Escape") || (pad && name == "guide") ||
        (pad && name == "b" && ui_->capture_strict()))
      ui_->cancel_capture();
    else if (!name.empty())
      ui_->capture_input(name, pad);
    dir_latched_ = true;  // poll_pad_directions: what ended the wait moves nothing while held
    return;
  }
  if (ui_->typing()) {
    // A challenge's name or line being typed: the system's text, and Backspace, Enter and Esc; other keys are letters,
    // not the menus'. A pad and the mouse go on as everywhere (A keeps what is typed, B what was there).
    if (e.type == SDL_EVENT_TEXT_INPUT && e.text.text) {
      ui_->keyboard_used();
      ui_->type_text(e.text.text);
      return;
    }
    if (e.type == SDL_EVENT_KEY_DOWN) {
      ui_->keyboard_used();
      const SDL_Scancode sc = e.key.scancode;
      // The replay board's name and code: Ctrl+V (Cmd+V on a Mac) pastes; the arrows move the caret, Page Up and Page
      // Down change the tab and Tab pastes, as they do without typing (the menus' key, below).
      const bool keeps = ui_->typing_keeps_arrows();
      if (keeps && sc == SDL_SCANCODE_V && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) && !e.key.repeat) {
        board_paste();
        return;
      }
      const bool menu_key = sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_DOWN || sc == SDL_SCANCODE_LEFT ||
                            sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_PAGEUP || sc == SDL_SCANCODE_PAGEDOWN ||
                            sc == SDL_SCANCODE_TAB;
      if (!(keeps && menu_key)) {
        if (sc == SDL_SCANCODE_BACKSPACE || (!e.key.repeat && (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER ||
                                                               sc == SDL_SCANCODE_ESCAPE)))
          ui_->type_key(sc);
        return;
      }
    }
  }
  if (ui_->page() == Page::kPause && practising() && input_.presses(e, Sys::kPracticeAgain)) {
    practice_again();  // Start again at one press, from the pause menu too
    return;
  }
  if (ui_->covers_game() && machine_ && !restart_.on && input_.presses(e, Sys::kClip)) {
    // Paused, or at a replay's end: the clip button saves the moments before the picture stopped.
    clip_button();
    return;
  }
  if (ui_->page() == Page::kPause && machine_ && !replay_done_) {
    // While paused, frame advance runs the board one frame and keeps it stopped; slow motion lets it go on at half
    // its rate.
    const bool step = input_.presses(e, Sys::kFrameAdvance), slow = input_.presses(e, Sys::kSlowMotion);
    if (step || slow) {
      mode_ = Mode::kGame;
      audio_.set_game_level(1);
      input_.release_keys();
      if (fullscreen_) SDL_HideCursor();
      stepping_ = step;
      steps_ = step ? 1 : 0;
      slow_ = slow;
      if (!player_) rec_.casual = true;
      last_tick_ns_ = SDL_GetTicksNS();
      frame_credit_ = 0;
      queued_avg_ = queue_target_;
      audio_.ui(UiSound::kMove, 0.8f);
      return;
    }
  }
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
      const SDL_Scancode sc = e.key.scancode;
      Nav n;
      switch (sc) {
        case SDL_SCANCODE_UP: case SDL_SCANCODE_W: n = Nav::kUp; break;
        case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: n = Nav::kDown; break;
        case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: n = Nav::kLeft; break;
        case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: n = Nav::kRight; break;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_Z:
          if (e.key.repeat) return;
          n = (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) && (e.key.mod & SDL_KMOD_SHIFT) ? Nav::kAdd
                                                                                                       : Nav::kConfirm;
          break;
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_X:
          if (e.key.repeat) return;
          n = Nav::kBack;
          break;
        case SDL_SCANCODE_Q: case SDL_SCANCODE_PAGEUP: n = Nav::kPrevTab; break;
        case SDL_SCANCODE_E: case SDL_SCANCODE_PAGEDOWN: n = Nav::kNextTab; break;
        case SDL_SCANCODE_TAB:
          if (e.key.repeat) return;
          n = Nav::kAlt;
          break;
        default: return;
      }
      ui_->nav(n, Device::kKeyboard);
      break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
      Nav n;
      switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: n = Nav::kConfirm; break;
        case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_GUIDE: n = Nav::kBack; break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: n = Nav::kPrevTab; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: n = Nav::kNextTab; break;
        case SDL_GAMEPAD_BUTTON_NORTH: n = Nav::kAlt; break;
        case SDL_GAMEPAD_BUTTON_WEST: n = Nav::kAdd; break;
        default: return;  // directions are polled (poll_pad_directions), so they repeat when held
      }
      ui_->nav(n, Device::kPad);
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      SDL_Event c = e;
      SDL_ConvertEventToRenderCoordinates(renderer_, &c);
      ui_->mouse_move(c.motion.x, c.motion.y);
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      SDL_Event c = e;
      SDL_ConvertEventToRenderCoordinates(renderer_, &c);
      ui_->mouse_down(c.button.x, c.button.y, c.button.button);
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: ui_->wheel(e.wheel.y); break;
    default: break;
  }
}

void App::poll_pad_directions() {
  const float now = ui_now();
  int dir = -1;
  for (int p = 0; p < 2 && dir < 0; ++p) dir = pad_direction(input_.pad(p));
  const Nav n[4] = {Nav::kUp, Nav::kDown, Nav::kLeft, Nav::kRight};
  // A direction bound on the Controls page is still held when the binding ends: it moves nothing until let go.
  if (ui_->capturing()) dir_latched_ = true;
  if (dir_latched_) {
    if (dir < 0 && !ui_->capturing()) dir_latched_ = false;
    held_dir_ = dir;
    return;
  }
  if (dir != held_dir_) {
    held_dir_ = dir;
    held_next_ = now + 0.38f;
    if (dir >= 0) {
      ui_->nav(n[dir], Device::kPad);
      poke("a pad's direction");
    }
  } else if (dir >= 0 && now >= held_next_) {
    // A held direction's repeat comes with no event: it is drawn as a press is.
    held_next_ = now + 0.075f;
    ui_->nav(n[dir], Device::kPad);
    poke("a pad's direction");
  }
}

bool App::pump_events() {
  SDL_Event e;
  bool any = false;
  // Before the events are read (reading them is when the system's list of screens changes): the screen the window is
  // on, so a screen pulled out from under it is known even with Automatic.
  shown_on_ = window_display();
  // The pads read now, as late as the keys: their presses come as events below (SDL's own updating is off: app.cpp).
  SDL_UpdateJoysticks();
  bool came = false, showed = false;
  while (SDL_PollEvent(&e)) {
    if (st_ && st_->note_wakes) ++st_->events_seen[e.type];  // what woke a menu at rest (selftest_light_frame.cpp)
    const bool shows = event_shows(e, input_);  // before the input takes it (an axis's crossing)
    any = any || shows;
    came = true;
    showed = showed || shows;
    if (st_ && st_->idle_test) {
      char b[48];
      std::snprintf(b, sizeof b, "event 0x%x%s", static_cast<unsigned>(e.type), shows ? "" : " (shows nothing)");
      ++wake_counts_[b];
    }
    // The gadgets' window takes nothing: a click, a move over it or a close asked of it is not the game's.
    if (gadget_window_.is_open()) {
      if (SDL_Window *w = SDL_GetWindowFromEvent(&e); w && SDL_GetWindowID(w) == gadget_window_.id()) {
        // Its own window's changes (shown again, resized, uncovered): drawn again.
        if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) {
          gadget_dirty_ = true;
          if (st_) ++st_->gadget_outside;
        }
        continue;
      }
    }
    switch (e.type) {
      case SDL_EVENT_QUIT:
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit_ = true; break;
      case SDL_EVENT_DROP_FILE:
        // A dropped ROM set is tried when no game is running; with a game, a dropped challenge is opened (any other
        // file is left alone).
        if (mode_ == Mode::kMessage && e.drop.data) {
          open_rom_set(path_from_utf8(e.drop.data));
        } else if (machine_ && e.drop.data) {
          const std::filesystem::path f = path_from_utf8(e.drop.data);
          if (looks_like_ghost(f))  // a ghost file, taken as the ghost
            take_ghost_file(f);
          else if (challenge_file_like(f))
            challenge_open_file(f, true);
          else
            runlog::line("a file dropped on the window, not a challenge: left alone");
        }
        break;
      default: {
        if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) window_seen(e);
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
            (e.key.scancode == SDL_SCANCODE_F11 ||
             (e.key.scancode == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)))) {
          // On the screen it is kept to, either way (apply_window). The self-test's hidden window goes by what it
          // was asked to be.
          const bool full = selftest_mode() ? window_applied_ > static_cast<int>(WindowMode::kWindowed) : fullscreen_;
          settings_.window = full ? WindowMode::kWindowed : last_full_;
          apply_window(e.key.scancode == SDL_SCANCODE_F11 ? "F11" : "Alt+Enter");
          save_settings_now();
          break;
        }
        if (e.type >= SDL_EVENT_DISPLAY_FIRST && e.type <= SDL_EVENT_DISPLAY_LAST) {
          // The self-test's one made-up screen never changes: the computer's own screens' events are not about it
          // (the screen picker's starts, which make up screens that do change, send their own).
          if (selftest_mode() && !opt_.screens) break;
          // A screen came, went or changed: looked at once every event of this loop is read.
          screens_dirty_ = true;
          if (e.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED || e.type == SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED ||
              e.type == SDL_EVENT_DISPLAY_MOVED)
            screen_resized_ = e.display.displayID;
          break;
        }
        if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) {
          pad_event(e);
          break;
        }
        if (e.type == SDL_EVENT_AUDIO_DEVICE_ADDED || e.type == SDL_EVENT_AUDIO_DEVICE_REMOVED) {
          audio_event(e);  // app_resume.cpp
          break;
        }
        // Keys and pads always reach the input (a key let go in a menu is let go in the game), after what reads
        // what the event newly presses.
        const bool key_down = e.type == SDL_EVENT_KEY_DOWN;
        // In play and in a replay the menus see no press: whose keys their hints (and the replay bar's) name follows
        // the last of the keyboard and the pad pressed here too.
        if (mode_ == Mode::kGame && key_down) ui_->keyboard_used();
        if (mode_ == Mode::kGame && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) ui_->set_device(Device::kPad);
        // A replay playing: its bar takes left and right, the shoulder buttons and the mouse (app_replay_bar.cpp).
        if (mode_ == Mode::kGame && player_ && replay_bar_event(e)) break;
        if (mode_ == Mode::kGame) {
          // The screenshot, and the pause menu: its binding, and always Esc and a pad's Guide button.
          const bool shot = screenshot_key(e);
          const bool menu = (key_down && e.key.scancode == SDL_SCANCODE_ESCAPE && !e.key.repeat) ||
                            (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) ||
                            input_.presses(e, Sys::kPause);
          const bool slow = input_.presses(e, Sys::kSlowMotion), step = input_.presses(e, Sys::kFrameAdvance);
          // The rank's story: its key, while the note at a game over shows (it never opens by itself).
          const bool rank = rank_note_on() && input_.presses(e, Sys::kRankStory);
          const bool again = practising() && input_.presses(e, Sys::kPracticeAgain);
          const bool clip = input_.presses(e, Sys::kClip);
          // A key that does these is not the game's.
          if (!key_down || !(shot || menu || slow || step || rank || again || clip)) input_.handle(e);
          if (clip) clip_button();  // beside any of the others: the clip is made on a board of its own
          if (shot)
            shot_wanted_ = true;
          else if (menu)
            pause();
          else if (rank)
            open_rank_live();
          else if (again)
            practice_again();
          else if (slow || step)
            play_speed_key(slow ? Sys::kSlowMotion : Sys::kFrameAdvance);
          break;
        }
        if (mode_ == Mode::kMenu) menu_event(e);
        if (!key_down) input_.handle(e);
        // Before a ROM set: the keys along the foot are those of the last of the keyboard and the pad pressed.
        if (mode_ == Mode::kMessage && (key_down || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) &&
            ui_->pad_in_use() == key_down) {
          ui_->set_device(key_down ? Device::kKeyboard : Device::kPad);
          if (message_make_) message_ = message_make_();
        }
        if (mode_ == Mode::kMessage && key_down && !e.key.repeat) {
          if (e.key.scancode == SDL_SCANCODE_ESCAPE) quit_ = true;
          if (e.key.scancode == SDL_SCANCODE_TAB) {
            settings_.language = next_language();
            apply_settings(false);
            save_settings_now();
          }
          // Enter: the system's picker for the set's zip; F: for a folder holding its files.
          if ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) && !pick_)
            pick(PickFor::kRomZip, -1);
          if (e.key.scancode == SDL_SCANCODE_F && !pick_) pick(PickFor::kRomFolder, -1);
        }
        if (mode_ == Mode::kMessage && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && !pick_) {
          // A pad: A or Start for the zip, Y for a folder (as the game data panel's Alt), X the language (as Tab), B
          // quits (as Esc): the screen needs no key.
          if (e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || e.gbutton.button == SDL_GAMEPAD_BUTTON_START)
            pick(PickFor::kRomZip, -1);
          if (e.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH) pick(PickFor::kRomFolder, -1);
          if (e.gbutton.button == SDL_GAMEPAD_BUTTON_WEST) {
            settings_.language = next_language();
            apply_settings(false);
            save_settings_now();
          }
        }
        if (mode_ == Mode::kMessage && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST)
          quit_ = true;  // as Esc, with the picker open too
        break;
      }
    }
  }
  if (screens_dirty_) {
    screens_dirty_ = false;
    if (st_) ++st_->gadget_outside;  // it marks the gadgets' screen to be drawn again
    if (screens_changed()) any = true;
  }
  const uint64_t pokes = redraw_until_ns_;
  if (mode_ == Mode::kMenu) poll_pad_directions();
  // The system's text input, on while a challenge's name or line is typed (an input method's window may come with it).
  if (const bool want = mode_ == Mode::kMenu && ui_->typing() != 0; want != text_input_on_) {
    text_input_on_ = want;
    if (want)
      SDL_StartTextInput(window_);
    else
      SDL_StopTextInput(window_);
  }
  // Player 1's pad Start held for a second opens the pause menu, for a stick with no Guide button.
  if (input_.start_held(ui_now(), mode_ == Mode::kGame)) {
    pause();
    any = true;
  }
  quiet_wake_ = came && !showed && !any && redraw_until_ns_ == pokes;  // woken for nothing it shows
  return any;
}

void App::window_seen(const SDL_Event &e) {
  // The self-test's window is hidden from the start and stays so: only the events its light-frame start sends count.
  if (selftest_mode() && !(st_ && st_->window_events)) return;
  if (SDL_GetWindowFromEvent(&e) != window_) return;
  switch (e.type) {
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_OCCLUDED:
      if (!hidden_) runlog::line("the window is out of sight: nothing is drawn until it is back (the game plays on)");
      hidden_ = true;
      break;
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
      if (hidden_) {
        hidden_ = false;
        poke();  // drawn at once
      }
      break;
    default: break;
  }
}

bool App::handle_actions() {
  bool any = false;
  if (ui_->settings_changed) {
    ui_->settings_changed = false;
    apply_settings(false);
    save_settings_now();
    // The enemy bullets' marks as now set, on the picture standing under the menus too.
    if (machine_ && game_drawn_ && (picture_marked_ || bullet_marks_on())) update_picture();
    // CPU timing is a board's from power-on. A board with no credit begun (booting or waiting behind the menus)
    // starts again with the new one, so the next credit has it; a credit under way keeps its own.
    if (machine_ && !player_ && !rec_.credit && !restart_.on && machine_->cpu_timing() != wanted_timing())
      restart_machine();
    // The ghost chosen: from now, or for a credit under way from its next stage (the player is told).
    if (machine_ && settings_.ghost != ghost_applied_) {
      const bool mid = ghost_follow_.present().started() && !ghost_follow_.present().over();
      refresh_ghost(true);
      restart_ghost();
      if (mid && ghost_on()) ui_->toast(tr(S::kGhostNextStage));
    }
    any = true;
  }
  while (!ui_->actions.empty()) {
    const Action a = ui_->actions.front();
    ui_->actions.pop_front();
    any = true;
    switch (a) {
      case Action::kOpenGameData:
      case Action::kCheckRomSet:
      case Action::kChooseRomSet:
      case Action::kChooseRomFolder:
      case Action::kOpenGameFolder:
      case Action::kForgetRomSet:
      case Action::kImportScores:
      case Action::kImportScoresFolder:
      case Action::kImportConfirm:
      case Action::kExportScores: game_data_action(a); break;
      case Action::kSwitchGame: switch_game(ui_->action_index); break;
      case Action::kCheckUpdatesNow:
        if (launcher_ || update_.running()) break;
        update_manual_ = true;
        if (selftest_mode()) {
          update_answer(std::nullopt, true);  // no network under the self-test: as offline
        } else {
          update_.start();
        }
        break;
      case Action::kOpenRelease:
        if (offered_ && !selftest_mode() && !SDL_OpenURL(offered_->url.c_str()))
          warn(std::string("cannot open the release page: ") + SDL_GetError());
        break;
      case Action::kSkipVersion:
        if (offered_) {
          settings_.skipped_version = offered_->version;
          save_settings_now();
          ui_->toast(format(tr(S::kUpdateSkipped), {offered_->version}));
        }
        break;
      case Action::kSaveState:
      case Action::kLoadState:
        if (a == Action::kSaveState)
          save_state(ui_->action_index);
        else if (!load_state(ui_->action_index))
          break;  // the slot stays open, the trouble said
        [[fallthrough]];
      case Action::kPlay:
      case Action::kResume:
        if (!machine_) break;
        stepping_ = false;  // a frame advance ends with the menu: the board goes on at its pace
        steps_ = 0;
        mode_ = Mode::kGame;
        audio_.set_game_level(1);
        input_.release_keys();
        if (fullscreen_) SDL_HideCursor();
        last_tick_ns_ = SDL_GetTicksNS();
        break;
      case Action::kQuitToMenu:
        practice_end();  // its credit is kept as a replay like any other
        restart_machine();
        ui_->open(Page::kTitle);
        break;
      case Action::kRestartCredit:
        practice_end();
        restart_machine();
        restart_ = {true, game_->coin_ready_frame, game_->coin_ready_frame + 60, game_->coin_ready_frame + 80};
        ui_->open(Page::kRestarting);
        break;
      case Action::kDeleteState:
        if (!game_ || ui_->action_index < 0 || ui_->action_index >= kStateSlots) break;
        collect_save_job(true);
        delete_state(state_file(opt_.data, game_id(), ui_->action_index));
        ui_->toast(fmt_one(tr(S::kSlotDeleted), std::to_string(ui_->action_index + 1)));
        refresh_slots();
        break;
      case Action::kListReplays: refresh_replays(); break;
      case Action::kWatchReplay:
        if (ui_->action_index >= 0 && ui_->action_index < static_cast<int>(replays_.size()))
          watch_replay(replays_[static_cast<size_t>(ui_->action_index)].file, 0, ui_->action_frame);
        break;
      case Action::kDeleteReplay:
        if (ui_->action_index >= 0 && ui_->action_index < static_cast<int>(replays_.size())) {
          delete_replay(replays_[static_cast<size_t>(ui_->action_index)].file);
          forget_kept_run(replays_[static_cast<size_t>(ui_->action_index)].file);  // a run kept from the board: its note
          ghost_replays_changed();  // it may have been the best run raced
          ui_->toast(tr(S::kReplayDeleted));
          refresh_replays();
          ui_->set_selection(Page::kReplays, std::clamp(ui_->selection(Page::kReplays), 0,
                                                        std::max(0, static_cast<int>(replays_.size()) - 1)));
        }
        break;
      case Action::kRestartReplay:
        if (player_) {
          const std::filesystem::path file = playing_file_;
          const bool shared = board_watching_;  // a shared run watched again is still the run open
          if (watch_replay(file)) board_watching_ = shared;  // if it cannot be read now, the replay goes on (said)
        }
        break;
      case Action::kStopReplay: stop_replay(); break;
      case Action::kQuit: quit_ = true; break;
      case Action::kOperatorMenu:
        if (!machine_) break;
        mode_ = Mode::kGame;
        audio_.set_game_level(1);
        input_.press(ibara::Button::test, true);
        test_frames_ = 6;
        if (fullscreen_) SDL_HideCursor();
        break;
      case Action::kOpenDataFolder:
        if (!selftest_mode()) {
          std::string url = "file:///" + path_to_utf8(opt_.data);
          std::replace(url.begin(), url.end(), '\\', '/');
          if (!SDL_OpenURL(url.c_str())) warn(std::string("cannot open the data folder: ") + SDL_GetError());
        }
        break;
      case Action::kSwapPads:
        // Each pad keeps the place it has now whenever it is plugged in again.
        input_.swap_players();
        settings_.controls.pad_guid = {input_.pad_guid(0), input_.pad_guid(1)};
        input_.set_controls(settings_.controls);
        save_settings_now();
        show_note(tr(S::kPadsSwapped));
        break;
      case Action::kFirstRunDone:
        settings_.first_run_done = true;
        save_settings_now();
        ui_->open(Page::kTitle);
        break;
      case Action::kRankOfReplay:
        if (ui_->action_index >= 0 && ui_->action_index < static_cast<int>(replays_.size())) {
          const ReplayEntry &e = replays_[static_cast<size_t>(ui_->action_index)];
          open_rank_of_replay(e.file, shown_time(e.head.recorded), true);
        }
        break;
      case Action::kRankOfBest: open_rank_of_best(); break;
      case Action::kRankOfReplayEnded:
        if (player_) open_rank_of_replay(playing_file_, shown_time(playing_.recorded), true);
        break;
      case Action::kRankMoment: rank_moment(ui_->action_index); break;
      case Action::kRankClose: close_rank(); break;
      case Action::kOpenMedia: open_media_folder(); break;
      case Action::kClipMark: clip_mark(); break;
      case Action::kClipClearMarks: clip_clear_marks(); break;
      case Action::kKeepScreen: keep_screen(true); break;
      case Action::kRevertScreen: keep_screen(false); break;
      case Action::kMuseumOpen: museum_open(); break;
      case Action::kMuseumPlay: museum_play(ui_->action_index); break;
      case Action::kMuseumStop: museum_stop(); break;
      case Action::kMuseumLoop: museum_view_.loop = !museum_view_.loop; break;
      case Action::kPracticeOpen: practice_open(); break;
      case Action::kPracticeLeave: practice_leave(); break;
      case Action::kPracticeStart: practice_start_now(ui_->practice_setup()); break;
      case Action::kPracticeMoments: practice_open_replay(ui_->action_index); break;
      case Action::kPracticeTakeOver: practice_take_over(); break;
      case Action::kPracticeCancel: practice_cancel(); break;
      case Action::kPracticeAgain: practice_again(); break;
      case Action::kPracticeChange: practice_change(); break;
      case Action::kPracticeTakeOverHere: practice_take_over_here(); break;
      case Action::kChallengeOpenFile: challenge_pick_file(); break;
      case Action::kChallengeStart: challenge_start(ui_->action_index); break;
      case Action::kChallengeCheckProof: challenge_check_proof(ui_->action_index); break;
      case Action::kChallengeSave: challenge_save(); break;
      case Action::kChallengeAgain: practice_again(); break;
      case Action::kChallengeBack: practice_change(); break;
      case Action::kChooseGhost:
        if (machine_ && !pick_) pick(PickFor::kGhostFile, -1);
        break;
      case Action::kSaveGhost:
        if (ui_->action_index >= 0 && ui_->action_index < static_cast<int>(replays_.size()))
          save_replay_ghost(replays_[static_cast<size_t>(ui_->action_index)].file);
        break;
      case Action::kBoardOpen:
      case Action::kBoardLeave:
      case Action::kBoardList:
      case Action::kBoardMore:
      case Action::kBoardRefresh:
      case Action::kBoardOpenRun:
      case Action::kBoardRunClose:
      case Action::kBoardWatch:
      case Action::kBoardRace:
      case Action::kBoardSaveRun:
      case Action::kShareStart:
      case Action::kShareRemove:
      case Action::kShareCopy:
      case Action::kShareClose:
      case Action::kBoardPaste: board_action(a); break;
    }
  }
  // A screen moved to and not answered for: back to the one before.
  if (keep_.on && ui_now() >= keep_.until) {
    keep_screen(false, true);
    any = true;
  }
  return any;
}

}  // namespace rg
