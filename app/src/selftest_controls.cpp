// The first start's Controls page, a rebinding and rapid fire in play, a pad plugged in and pulled out; and the second
// start's free play (app_selftest.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <string_view>

#include "app.h"
#include "cpu_time.h"
#include "hud.h"
#include "ink_log.h"
#include "miniz.h"
#include "selftest_groups.h"
#include "selftest_parts.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {

using namespace selftest_parts;
using selftest::ink_problems;
using selftest::upper;

void App::add_controls_steps() {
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
  auto press = [&](SDL_Scancode sc) {
    S_.push_back(key(sc));
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // Settings, its Controls page (whichever it opened on), then every key and button; and back to the menu it began at.
  auto to_controls = [&] {
    select_entry(4);  // Settings
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this] {
      if (ui_->page() == Page::kSettings && ui_->tab() == 2) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, SDL_SCANCODE_E, true);
        push_key(window_, SDL_SCANCODE_E, false);
      }
      return st_->stage_frames > 200;
    });
    S_.push_back(wait(4));
    press(SDL_SCANCODE_RETURN);
  };
  const int shot = bind_index(0, Act::kA), bomb = bind_index(0, Act::kB), rapid = bind_index(0, Act::kRapidA);
  auto keys_of = [this](int i) { return settings_.controls.bind[static_cast<size_t>(i)].keys; };

  // settings-controls: Controls from the pause menu. Player 1's Shot takes K (Enter, then the key); Rapid shot's
  // rate goes up a step (Left to its rate, Enter); Bomb takes A, player 2's Shot, and the page shows the two sharing
  // it; then Tab clears Bomb's key and X is bound again.
  to_controls();
  S_.push_back(wait(kSettle));
  select_entry(static_cast<int>(Act::kA));
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_K);
  select_entry(static_cast<int>(Act::kRapidA));
  press(SDL_SCANCODE_LEFT);
  press(SDL_SCANCODE_RETURN);
  select_entry(static_cast<int>(Act::kB));
  press(SDL_SCANCODE_RETURN);
  S_.push_back(key(SDL_SCANCODE_A));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const bool on_page = ui_->page() == Page::kControls && ui_->controls_tab() == 0 && ui_->covers_game();
    const std::vector<int> clash = conflicts(settings_.controls, bomb, 0);
    const bool shows_clash = clash.size() == 1 && clash[0] == bind_index(1, Act::kA) &&
                             shared_input(settings_.controls, bomb, "A", 0);
    const Settings disk = settings_on_disk(opt_.data);
    const int rate = settings_.controls.bind[static_cast<size_t>(rapid)].rate;
    const bool ok = on_page && keys_of(shot) == std::vector<std::string>{"K"} &&
                    disk.controls.bind[static_cast<size_t>(shot)].keys == std::vector<std::string>{"K"} &&
                    keys_of(bomb) == std::vector<std::string>{"A"} && shows_clash && rate == 20 &&
                    disk.controls.bind[static_cast<size_t>(rapid)].rate == 20 && !ui_->capturing();
    st_->ctl_note = std::string(on_page ? "the Controls page over the paused game" : "NOT the Controls page") +
                     "; Shot rebound to " + (keys_of(shot).empty() ? "nothing" : keys_of(shot)[0]) +
                     " (settings.toml holds it), Rapid shot's rate " + std::to_string(rate) + "/s, Bomb on A " +
                     (shows_clash ? "shown sharing it with Player 2's Shot" : "NOT shown as a clash");
    std::string note;
    st_->ctl_shot = shoot("settings-controls.png", note);
    st_->ctl_ok = ok;
    return true;
  });
  press(SDL_SCANCODE_TAB);  // clear Bomb's key
  S_.push_back([=, this] {
    st_->ctl_cleared = keys_of(bomb).empty();
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_X);
  S_.push_back([=, this] {
    const bool restored = keys_of(bomb) == std::vector<std::string>{"X"} &&
                          conflicts(settings_.controls, bomb, 0).empty();
    step("settings-controls", st_->ctl_ok && st_->ctl_cleared && restored && st_->ctl_shot,
         "settings-controls.png",
         st_->ctl_note + "; Tab " + (st_->ctl_cleared ? "cleared it" : "did NOT clear it") + ", X " +
             (restored ? "bound again with nothing shared" : "NOT bound again"));
    return true;
  });

  // controls-add-input: on Button D, Shift+Enter then B gives its key cell a second key (V and B); on its pad cell
  // the pad's X (Add) then the d-pad's Up, held, gives it the d-pad too (Y and D-pad Up), and the held direction
  // moves neither the row nor the column. Enter then V, and Enter then the pad's Y, put the defaults back.
  const int button_d = bind_index(0, Act::kD);
  auto pad_button = [this](SDL_GamepadButton b, bool down) {
    return [this, b, down] {
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, down);
      return true;
    };
  };
  auto pads_of = [this](int i) { return settings_.controls.bind[static_cast<size_t>(i)].pad; };
  select_entry(static_cast<int>(Act::kD));
  S_.push_back([this] {
    if (ui_->controls_column() == 1) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, ui_->controls_column() > 1 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, true);
      push_key(window_, ui_->controls_column() > 1 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, false);
    }
    return false;
  });
  S_.push_back(wait(3));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_RETURN, true, SDL_KMOD_LSHIFT);
    push_key(window_, SDL_SCANCODE_RETURN, false, SDL_KMOD_LSHIFT);
    return true;
  });
  S_.push_back(wait(4));
  press(SDL_SCANCODE_B);
  press(SDL_SCANCODE_RIGHT);  // the pad cell
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_WEST, true));
  S_.push_back(wait(2));
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_WEST, false));
  S_.push_back(wait(4));
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP, true));
  S_.push_back(wait(40));  // past the menus' repeat delay
  S_.push_back([=, this] {
    st_->add_row = ui_->selection(Page::kControls);
    st_->add_col = ui_->controls_column();
    st_->add_keys = keys_of(button_d);
    st_->add_pad = pads_of(button_d);
    return true;
  });
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP, false));
  S_.push_back(wait(4));
  press(SDL_SCANCODE_RETURN);
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_NORTH, true));
  S_.push_back(wait(2));
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_NORTH, false));
  S_.push_back(wait(4));
  press(SDL_SCANCODE_LEFT);
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_V);
  S_.push_back([=, this] {
    auto list = [](const std::vector<std::string> &v) {
      std::string s;
      for (const std::string &x : v) s += (s.empty() ? "" : " and ") + x;
      return s.empty() ? std::string("nothing") : s;
    };
    const Settings disk = settings_on_disk(opt_.data);
    const bool added = st_->add_keys == std::vector<std::string>{"V", "B"} &&
                       st_->add_pad == std::vector<std::string>{"y", "dpup"};
    const bool still = st_->add_row == static_cast<int>(Act::kD) && st_->add_col == 2;
    const bool back = keys_of(button_d) == std::vector<std::string>{"V"} &&
                      pads_of(button_d) == std::vector<std::string>{"y"} &&
                      disk.controls.bind[static_cast<size_t>(button_d)] == default_binding(button_d);
    step("controls-add-input", added && still && back && !ui_->capturing(), "",
         "Button D took a second input with Add: keys " + list(st_->add_keys) + ", pad " + list(st_->add_pad) +
             (added ? "" : " (want V and B, y and dpup)") + "; the d-pad held after binding it " +
             (still ? "moved nothing" : "MOVED the selection to row " + std::to_string(st_->add_row) + ", column " +
                                           std::to_string(st_->add_col)) +
             "; Enter rebound each cell to one input: " + (back ? "the defaults again" : "NOT the defaults"));
    return true;
  });

  // controls-rate-mouse: a click on Rapid shot's left chevron lowers its rate a step (20 to 15), on the right one
  // raises it again.
  const int rapid_row = static_cast<int>(Act::kRapidA);
  select_entry(rapid_row);
  S_.push_back(wait(4));
  auto click_chevron = [=, this](int kind) {
    return [=, this] {
      float x = 0, y = 0;
      const bool found = ui_->target(kind, rapid_row, x, y);
      if (found) ui_->mouse_down(x, y, SDL_BUTTON_LEFT);
      const int rate_after = settings_.controls.bind[static_cast<size_t>(rapid)].rate;
      (kind == 2 ? st_->rate_left_found : st_->rate_right_found) = found;
      (kind == 2 ? st_->rate_lowered : st_->rate_raised) = rate_after;
      return true;
    };
  };
  S_.push_back(click_chevron(2));
  S_.push_back(wait(4));
  S_.push_back(click_chevron(3));
  S_.push_back(wait(4));
  S_.push_back([=, this] {
    const int disk = settings_on_disk(opt_.data).controls.bind[static_cast<size_t>(rapid)].rate;
    const bool ok = st_->rate_left_found && st_->rate_right_found && st_->rate_lowered == 15 &&
                    st_->rate_raised == 20 && disk == 20 && ui_->controls_column() == 0;
    step("controls-rate-mouse", ok, "",
         std::string(st_->rate_left_found && st_->rate_right_found ? "" : "a chevron was NOT drawn; ") +
             "Rapid shot at 20/s: a click on its left chevron set " + std::to_string(st_->rate_lowered) +
             "/s (want 15), on the right one " + std::to_string(st_->rate_raised) + "/s (want 20); settings.toml " +
             std::to_string(disk));
    return true;
  });

  // rebind-persists (in play): K presses the game's shot input (PORT_D bit 4, low when pressed), Z no longer does.
  press(SDL_SCANCODE_ESCAPE);  // Settings
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the game
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back(wait(3));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_K, true);
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([this] {
    st_->new_key_presses = !(machine_->input_ports()[1] & 0x10);
    push_key(window_, SDL_SCANCODE_K, false);
    push_key(window_, SDL_SCANCODE_Z, true);
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([=, this] {
    st_->old_key_presses = !(machine_->input_ports()[1] & 0x10);
    push_key(window_, SDL_SCANCODE_Z, false);
    const Settings disk = settings_on_disk(opt_.data);
    const bool written = disk.controls.bind[static_cast<size_t>(shot)].keys == std::vector<std::string>{"K"};
    st_->log->rebind_drives_port = written && st_->new_key_presses && !st_->old_key_presses;
    st_->log->rebind_note = std::string("the first start bound Shot to K on the Controls page; settings.toml ") +
                            (written ? "holds K" : "does NOT hold K") + "; in play K " +
                            (st_->new_key_presses ? "pressed" : "did NOT press") + " the game's shot input and Z " +
                            (st_->old_key_presses ? "STILL pressed it" : "no longer did");
    return true;
  });
  S_.push_back(wait(4));

  // rapid-fire-rate: Rapid shot (Left Shift) held for 120 frames at 20 a second: 40 presses of the shot input.
  S_.push_back([this] {
    st_->rapid_frames = 0;
    st_->rapid_presses = st_->rapid_down = 0;
    st_->rapid_last = false;
    push_key(window_, SDL_SCANCODE_LSHIFT, true);
    return true;
  });
  S_.push_back([this] { return st_->rapid_frames >= 120; });
  S_.push_back([=, this] {
    push_key(window_, SDL_SCANCODE_LSHIFT, false);
    const int rate = settings_.controls.bind[static_cast<size_t>(rapid)].rate;
    const int want = rate * 120 / kRapidFrameRate;
    const bool ok = rate == 20 && st_->rapid_presses == want && st_->rapid_down > 120 / 4 && st_->rapid_down < 120 * 3 / 4;
    step("rapid-fire-rate", ok, "",
         "Rapid shot (Left Shift) held for 120 frames at " + std::to_string(rate) + " a second: the game's shot input " +
             "was pressed " + std::to_string(st_->rapid_presses) + " times (want " + std::to_string(want) + "), down in " +
             std::to_string(st_->rapid_down) + " of the 120 frames");
    st_->rapid_frames = -1;
    return true;
  });
  S_.push_back(wait(4));

  // fast-forward: held (Insert), the board runs three frames a loop (the self-test's loop runs one) and plays no
  // sound; let go, one again. A stage runs before its loop's frames.
  S_.push_back([this] {
    st_->ff_from = machine_->frame();
    st_->ff_loops = 0;
    st_->ff_sound = 0;
    push_key(window_, SDL_SCANCODE_INSERT, true);
    return true;
  });
  S_.push_back([this] {
    st_->ff_sound = std::max(st_->ff_sound, audio_.queued());
    return ++st_->ff_loops >= 20;
  });
  S_.push_back([this] {
    st_->ff_ran = machine_->frame() - st_->ff_from;
    st_->ff_back = machine_->frame();
    push_key(window_, SDL_SCANCODE_INSERT, false);
    return true;
  });
  S_.push_back([=, this] {
    const uint64_t want = static_cast<uint64_t>(kFastForward) * static_cast<uint64_t>(st_->ff_loops + 1);
    const uint64_t after = machine_->frame() - st_->ff_back;
    const bool ok = st_->ff_ran == want && st_->ff_sound == 0 && after == 1;
    step("fast-forward", ok, "",
         "Insert held for " + std::to_string(st_->ff_loops + 1) + " loops: the board ran " +
             std::to_string(st_->ff_ran) + " frames (want " + std::to_string(want) + "), " +
             std::to_string(st_->ff_sound) + " sound samples queued; let go, " + std::to_string(after) +
             " frame in the next loop");
    return true;
  });
  S_.push_back(wait(4));

  // pad-hotplug: a second pad plugged in during play becomes player 2's; Controls > System > Swap the players' pads
  // makes it player 1's and the first player 2's, and again back; pulled out, it pauses the game.
  S_.push_back([this] {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.name = "Rose Garden second pad";
    desc.vendor_id = 0x1209;  // another pad than the first, to SDL's GUID as well as by name
    desc.product_id = 0x5247;
    st_->pad2_id = SDL_AttachVirtualJoystick(&desc);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([this] {
    st_->pad2_player = input_.player_of_pad(st_->pad2_id);
    st_->pad2_note = note_;
    st_->probe_ok.clear();
    return true;
  });

  // pad-inputs: with two pads in, each pad input pressed alone presses its own bit on the board's ports (C, D for
  // player 1, L for player 2; low when pressed) and no other: player 1's pad moves and fires player 1, player 2's
  // player 2.
  struct Probe {
    const char *what;
    bool second;  // on the second pad (player 2's)
    bool axis;
    int code, value;
    int port;  // 0 C, 1 D, 2 L
    uint8_t bit;
  };
  static const Probe kProbes[] = {
      {"pad 1 D-pad Up", false, false, SDL_GAMEPAD_BUTTON_DPAD_UP, 1, 1, 0x01},
      {"pad 1 D-pad Down", false, false, SDL_GAMEPAD_BUTTON_DPAD_DOWN, 1, 1, 0x02},
      {"pad 1 L stick left", false, true, SDL_GAMEPAD_AXIS_LEFTX, -32767, 1, 0x04},
      {"pad 1 L stick right", false, true, SDL_GAMEPAD_AXIS_LEFTX, 32767, 1, 0x08},
      {"pad 1 A", false, false, SDL_GAMEPAD_BUTTON_SOUTH, 1, 1, 0x10},
      {"pad 1 B", false, false, SDL_GAMEPAD_BUTTON_EAST, 1, 1, 0x20},
      {"pad 1 X", false, false, SDL_GAMEPAD_BUTTON_WEST, 1, 1, 0x40},
      {"pad 1 Y", false, false, SDL_GAMEPAD_BUTTON_NORTH, 1, 1, 0x80},
      {"pad 1 Start", false, false, SDL_GAMEPAD_BUTTON_START, 1, 0, 0x10},
      {"pad 1 RB (rapid shot)", false, false, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 1, 1, 0x10},
      {"pad 2 A", true, false, SDL_GAMEPAD_BUTTON_SOUTH, 1, 2, 0x10},
      {"pad 2 D-pad Right", true, false, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 1, 2, 0x08},
      {"pad 2 L stick up", true, true, SDL_GAMEPAD_AXIS_LEFTY, -32767, 2, 0x01},
      {"pad 2 Start", true, false, SDL_GAMEPAD_BUTTON_START, 1, 0, 0x20},
  };
  auto probe_set = [this](const Probe &p, bool on) {
    SDL_Joystick *j = p.second ? SDL_GetJoystickFromID(st_->pad2_id) : st_->pad;
    if (!j) return;
    if (p.axis)
      SDL_SetJoystickVirtualAxis(j, p.code, static_cast<Sint16>(on ? p.value : 0));
    else
      SDL_SetJoystickVirtualButton(j, p.code, on);
  };
  for (const Probe &p : kProbes) {
    S_.push_back([this, &p, probe_set] {
      st_->probe_ok.push_back(false);
      st_->probe_before = machine_->input_ports();
      probe_set(p, true);
      return true;
    });
    // Up to 8 frames for the ports to show it (rapid fire lets go for part of each period).
    S_.push_back([this, &p, probe_set] {
      std::array<uint8_t, 3> want = st_->probe_before;
      const size_t port = static_cast<size_t>(p.port);
      want[port] = static_cast<uint8_t>(want[port] & ~p.bit);
      const bool idle = (st_->probe_before[port] & p.bit) != 0;
      const bool seen = idle && machine_->input_ports() == want;
      // Player 1's Start is the game's once it is let go (held, it opens the pause menu).
      if (!p.second && p.code == SDL_GAMEPAD_BUTTON_START && st_->stage_frames == 3) probe_set(p, false);
      if (!seen && st_->stage_frames < 8) return false;
      st_->probe_ok.back() = seen;
      probe_set(p, false);
      return true;
    });
    S_.push_back(wait(4));
  }
  S_.push_back([=, this] {
    std::string failed;
    int good = 0;
    for (size_t k = 0; k < st_->probe_ok.size(); ++k) {
      if (st_->probe_ok[k])
        ++good;
      else
        failed += std::string(failed.empty() ? "" : ", ") + kProbes[k].what;
    }
    const int all = static_cast<int>(std::size(kProbes));
    const bool ok = st_->pad2_player == 1 && good == all && static_cast<int>(st_->probe_ok.size()) == all;
    step("pad-inputs", ok, "",
         std::to_string(good) + " of " + std::to_string(all) +
             " pad inputs, each pressed alone in play with two pads in, pressed their own bit on the board's ports "
             "and no other (player 1's pad on ports C and D, player 2's on C and L)" +
             (failed.empty() ? "" : "; FAILED: " + failed));
    return true;
  });

  add_hold_start_steps();  // selftest_before_rom.cpp

  // Swap, then swap back, from the pause menu's Controls > System.
  press(SDL_SCANCODE_ESCAPE);
  to_controls();
  S_.push_back([this] {  // to System, from whichever of the page's tabs was open last
    if (ui_->controls_tab() == 2) return true;
    if (st_->stage_frames % 4 == 0) {
      push_key(window_, SDL_SCANCODE_E, true);
      push_key(window_, SDL_SCANCODE_E, false);
    }
    return false;
  });
  S_.push_back(wait(4));
  select_entry(kSystems + 2);  // Swap the players' pads
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    const Settings disk = settings_on_disk(opt_.data);
    st_->swapped = input_.player_of_pad(st_->pad2_id) == 0 && input_.player_of_pad(st_->pad_id) == 1;
    st_->swap_written = !disk.controls.pad_guid[0].empty() && disk.controls.pad_guid[0] == input_.pad_guid(0) &&
                        disk.controls.pad_guid[1] == input_.pad_guid(1) && disk.controls.pad_guid[0] != disk.controls.pad_guid[1];
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    const Settings disk = settings_on_disk(opt_.data);
    st_->swapped_back = input_.player_of_pad(st_->pad2_id) == 1 && input_.player_of_pad(st_->pad_id) == 0 &&
                        disk.controls.pad_guid[0] == input_.pad_guid(0);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // Settings
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the game
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back(wait(3));
  S_.push_back([this] {
    if (st_->pad2_id) SDL_DetachVirtualJoystick(st_->pad2_id);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    const SDL_JoystickID gone = st_->pad2_id;
    st_->pad2_id = 0;
    const bool joined = st_->pad2_player == 1 && st_->pad2_note.find("Player 2") != std::string::npos;
    const bool paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause && !input_.pad(1) &&
                        input_.player_of_pad(gone) < 0 && input_.player_of_pad(st_->pad_id) == 0;
    step("pad-hotplug", gone && joined && st_->swapped && st_->swap_written && st_->swapped_back && paused, "",
         std::string(gone ? "a second virtual pad was plugged in during play" : "NO second pad could be made") +
             (joined ? ": player 2's (\"" + st_->pad2_note + "\")" : ": NOT player 2's") + "; Swap the players' pads " +
             (st_->swapped ? "made it player 1's" : "did NOT swap them") +
             (st_->swap_written ? " (settings.toml keeps each pad's place)" : " (NOT written to settings.toml)") + " and " +
             (st_->swapped_back ? "back" : "NOT back") + "; pulled out in play, " +
             (paused ? "the game paused, player 1 keeps the first pad (\"" + note_ + "\")" : "the game did NOT pause"));
    return true;
  });
}

void App::add_free_play_steps() {
  auto &S_ = st_->script;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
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
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // Settings, its Controls page (whichever it opened on), then every key and button; and back to the menu it began at.
  auto to_controls = [&] {
    select_entry(4);  // Settings
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this] {
      if (ui_->page() == Page::kSettings && ui_->tab() == 2) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, SDL_SCANCODE_E, true);
        push_key(window_, SDL_SCANCODE_E, false);
      }
      return st_->stage_frames > 200;
    });
    S_.push_back(wait(4));
    press(SDL_SCANCODE_RETURN);
  };
  // Title > Settings > Controls > System > Free-play coin on Start.
  press(SDL_SCANCODE_ESCAPE);  // the title menu
  to_controls();
  press(SDL_SCANCODE_E);
  press(SDL_SCANCODE_E);
  select_entry(kSystems + 1);  // the row after the system's bindings and Hold Start
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    st_->ctl_shot = ui_->page() == Page::kControls && ui_->controls_tab() == 2 && shoot("controls-system.png", note);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // Settings
  press(SDL_SCANCODE_ESCAPE);
  // Play once the board takes a coin, then Start alone (key 1), and the ship chosen with fire as the coin-start
  // scenario does.
  S_.push_back([this] { return machine_ && game_ && machine_->frame() >= game_->coin_ready_frame + 10; });
  select_entry(0);
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back([this] {
    st_->free_start_frame = machine_->frame() + 1;
    push_key(window_, SDL_SCANCODE_1, true);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_1, false);
    return true;
  });
  S_.push_back([this] {
    // Fire 170 and 270 frames after Start, then held; the stage's name looked for every 15 frames.
    const uint64_t since = machine_->frame() - st_->free_start_frame;
    if (st_->pad) {
      SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH,
                                   (since >= 170 && since < 176) || (since >= 270 && since < 276) || since >= 370);
    }
    if (since % 15 == 0 && since >= 300) {
      st_->free_hud = read_hud(machine_->work_ram(), "PORTTOWN");
      st_->free_reached = st_->free_hud.found;
    }
    if (!st_->free_reached && since < 1200) return false;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    return true;
  });
  S_.push_back([this] {
    const Settings disk = settings_on_disk(opt_.data);
    const uint64_t coin_at = st_->free_first_coin - st_->free_start_frame;
    const uint64_t start_at = st_->free_first_start - st_->free_start_frame;
    const bool sequence = st_->free_coin_frames > 0 && st_->free_start_frames > 0 && st_->free_first_coin != 0 &&
                          st_->free_first_start > st_->free_first_coin;
    // The stage's texts: its name and the 1P score (the credit line can read otherwise from a saved EEPROM:
    // findings.md).
    const bool ok = disk.controls.free_play && settings_.controls.free_play && sequence && st_->free_reached &&
                    st_->free_hud.score1 >= 0 && st_->ctl_shot;
    st_->log->steps.push_back(
        {"free-play-start", ok, "controls-system.png",
         std::string("free play turned on under Controls > System (settings.toml ") +
             (disk.controls.free_play ? "holds it" : "does NOT hold it") + "); only Start was pressed: the board saw " +
             (sequence ? "a coin for " + std::to_string(st_->free_coin_frames) + " frames from frame +" +
                             std::to_string(coin_at) + ", then Start for " + std::to_string(st_->free_start_frames) +
                             " frames from +" + std::to_string(start_at)
                       : "NO coin and Start from the program") +
             "; " +
             (st_->free_reached ? "the credit began: stage 1's name PORTTOWN on screen, 1P score " +
                                      std::to_string(st_->free_hud.score1) + " (text: " +
                                      st_->free_hud.around.substr(0, 56) + ")"
                                : "the stage was NOT reached") +
             (st_->ctl_shot ? "" : "; NO picture of the System page")});
    return true;
  });
}

}  // namespace rg
