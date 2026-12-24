#include "input.h"

#include <algorithm>
#include <cstdlib>

namespace rg {
namespace {

using B = ibara::Button;

// How far a stick must lean to press a direction: half its travel; a trigger, a third of its travel.
constexpr int kStickThreshold = 16384;
constexpr int kTriggerThreshold = 11000;

// Free play: the coin is held for the first 6 frames after Start, Start itself for 6 frames from frame 30, once the
// game has counted the coin (findings.md, "Free play").
constexpr int kFreeCoinFrames = 6, kFreeStartAt = 30, kFreeStartFrames = 6;

// A pad's Start held this long opens the pause menu; a shorter press is given to the game for this many frames, as long
// as a quick press by hand lasts.
constexpr float kStartHoldSeconds = 1.0f;
constexpr int kStartTapFrames = 6;

}  // namespace

void Input::close() {
  for (Slot &s : players_)
    if (s.pad) SDL_CloseGamepad(s.pad);
  for (SDL_Gamepad *p : extra_) SDL_CloseGamepad(p);
  players_ = {};
  extra_.clear();
}

Input::PadInput Input::resolve_pad(const std::string &name) {
  PadInput in;
  const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name.c_str());
  if (b != SDL_GAMEPAD_BUTTON_INVALID) {
    in.code = b;
    return in;
  }
  std::string axis = name;
  if (!axis.empty() && (axis.back() == '+' || axis.back() == '-')) {
    in.dir = axis.back() == '-' ? -1 : 1;
    axis.pop_back();
  }
  const SDL_GamepadAxis a = SDL_GetGamepadAxisFromString(axis.c_str());
  if (a != SDL_GAMEPAD_AXIS_INVALID) {
    in.axis = true;
    in.code = a;
  }
  return in;
}

bool Input::axis_on(int axis, int dir, int value) {
  if (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) return value > kTriggerThreshold;
  return dir < 0 ? value < -kStickThreshold : value > kStickThreshold;
}

void Input::set_controls(const Controls &c) {
  controls_ = c;
  for (int i = 0; i < kBinds; ++i) {
    const Binding &b = c.bind[static_cast<size_t>(i)];
    auto &keys = keys_of_[static_cast<size_t>(i)];
    auto &pads = pad_of_[static_cast<size_t>(i)];
    keys.clear();
    pads.clear();
    for (const std::string &k : b.keys)
      if (const SDL_Scancode sc = SDL_GetScancodeFromName(k.c_str()); sc != SDL_SCANCODE_UNKNOWN) keys.push_back(sc);
    for (const std::string &p : b.pad)
      if (const PadInput in = resolve_pad(p); in.code >= 0) pads.push_back(in);
  }
}

std::string Input::pad_guid(int player) const {
  SDL_Gamepad *p = pad(player);
  if (!p) return {};
  char text[64];
  SDL_GUIDToString(SDL_GetGamepadGUIDForID(SDL_GetGamepadID(p)), text, sizeof text);
  return text;
}

void Input::add_pad(SDL_JoystickID id) {
  for (const Slot &s : players_)
    if (s.pad && s.id == id) return;
  for (SDL_Gamepad *p : extra_)
    if (SDL_GetGamepadID(p) == id) return;
  if (virtual_only_ && !SDL_IsJoystickVirtual(id)) return;
  SDL_Gamepad *pad = SDL_OpenGamepad(id);
  if (!pad) return;
  char text[64];
  SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), text, sizeof text);
  // The pad a player chose goes to that player, before any other; else the first free place.
  for (size_t p = 0; p < 2; ++p)
    if (!players_[p].pad && !controls_.pad_guid[p].empty() && controls_.pad_guid[p] == text) {
      players_[p] = {id, pad};
      return;
    }
  for (size_t p = 0; p < 2; ++p)
    if (!players_[p].pad) {
      players_[p] = {id, pad};
      return;
    }
  extra_.push_back(pad);
}

void Input::remove_pad(SDL_JoystickID id) {
  for (auto it = axis_.begin(); it != axis_.end();) it = it->first.first == id ? axis_.erase(it) : std::next(it);
  for (Slot &s : players_)
    if (s.pad && s.id == id) {
      SDL_CloseGamepad(s.pad);
      s = {};
      // A pad waiting without a player takes the free place.
      if (!extra_.empty()) {
        s = {SDL_GetGamepadID(extra_.front()), extra_.front()};
        extra_.erase(extra_.begin());
      }
      return;
    }
  for (auto it = extra_.begin(); it != extra_.end(); ++it)
    if (SDL_GetGamepadID(*it) == id) {
      SDL_CloseGamepad(*it);
      extra_.erase(it);
      return;
    }
}

void Input::swap_players() { std::swap(players_[0], players_[1]); }

bool Input::handle(const SDL_Event &e) {
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      if (e.key.scancode < SDL_SCANCODE_COUNT) keys_[e.key.scancode] = e.type == SDL_EVENT_KEY_DOWN;
      return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: axis_[{e.gaxis.which, e.gaxis.axis}] = e.gaxis.value; return true;
    case SDL_EVENT_GAMEPAD_ADDED: add_pad(e.gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_REMOVED: remove_pad(e.gdevice.which); return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST: release_keys(); return false;
    default: return false;
  }
}

bool Input::pad_input_held(SDL_Gamepad *pad, const PadInput &in) const {
  if (!pad) return false;
  if (in.axis) return axis_on(in.code, in.dir, SDL_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(in.code)));
  return SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(in.code));
}

bool Input::key_held(int i) const {
  for (const SDL_Scancode sc : keys_of_[static_cast<size_t>(i)])
    if (keys_[sc]) return true;
  return false;
}

bool Input::held(int i) const { return key_held(i) || pad_held(i); }

bool Input::start_held(float now, bool live) {
  if (!live || !controls_.hold_start_pause) {
    start_pad_ = StartPad::kSpent;
    start_tap_ = 0;
    return false;
  }
  if (!pad_held(bind_index(0, Act::kStart))) {
    if (start_pad_ == StartPad::kDown) start_tap_ = kStartTapFrames;  // let go in time: it was Start
    start_pad_ = StartPad::kUp;
    return false;
  }
  if (start_pad_ == StartPad::kUp) {
    start_pad_ = StartPad::kDown;
    start_since_ = now;
  }
  if (start_pad_ != StartPad::kDown || now - start_since_ < kStartHoldSeconds) return false;
  start_pad_ = StartPad::kSpent;
  return true;
}

bool Input::pad_held(int i) const {
  const auto &pads = pad_of_[static_cast<size_t>(i)];
  if (pads.empty()) return false;
  auto on_pad = [&](SDL_Gamepad *p) {
    for (const PadInput &in : pads)
      if (pad_input_held(p, in)) return true;
    return false;
  };
  if (!is_system(i)) return on_pad(pad(player_of(i)));
  for (const Slot &s : players_)
    if (on_pad(s.pad)) return true;
  for (SDL_Gamepad *p : extra_)
    if (on_pad(p)) return true;
  return false;
}

std::string Input::pressed_name(const SDL_Event &e, bool &is_pad) const {
  is_pad = false;
  if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
    const char *n = SDL_GetScancodeName(e.key.scancode);
    return n ? n : "";
  }
  is_pad = true;
  if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    const char *n = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(e.gbutton.button));
    return n ? n : "";
  }
  if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
    const int dir = e.gaxis.value < 0 ? -1 : 1;
    const auto it = axis_.find({e.gaxis.which, e.gaxis.axis});
    const int before = it == axis_.end() ? 0 : it->second;
    if (!axis_on(e.gaxis.axis, dir, e.gaxis.value) || axis_on(e.gaxis.axis, dir, before)) return {};
    const char *n = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(e.gaxis.axis));
    if (!n) return {};
    const bool trigger = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    return std::string(n) + (trigger ? "" : dir < 0 ? "-" : "+");
  }
  return {};
}

bool Input::axis_crosses(const SDL_Event &e) const {
  if (e.type != SDL_EVENT_GAMEPAD_AXIS_MOTION) return false;
  const auto it = axis_.find({e.gaxis.which, e.gaxis.axis});
  const int before = it == axis_.end() ? 0 : it->second;
  for (const int dir : {-1, 1})
    if (axis_on(e.gaxis.axis, dir, before) != axis_on(e.gaxis.axis, dir, e.gaxis.value)) return true;
  return false;
}

bool Input::presses(const SDL_Event &e, Sys s) const {
  bool is_pad = false;
  const std::string name = pressed_name(e, is_pad);
  if (name.empty()) return false;
  const Binding &b = controls_.bind[static_cast<size_t>(bind_index(s))];
  if (!is_pad) {
    for (const std::string &k : b.keys)
      if (SDL_GetScancodeFromName(k.c_str()) == e.key.scancode) return true;
    return false;
  }
  return std::find(b.pad.begin(), b.pad.end(), name) != b.pad.end();
}

void Input::apply(ibara::Machine &m, bool live) {
  std::array<bool, static_cast<size_t>(B::count)> on{};
  auto set = [&](B b) { on[static_cast<size_t>(b)] = true; };
  for (int i = 0; i < kBinds; ++i) {
    ibara::Button b;
    if (!live || is_rapid(i) || !board_button(i, b)) continue;
    if (i == bind_index(0, Act::kStart) && controls_.hold_start_pause) {
      if (start_tap_ > 0) --start_tap_, set(b);  // the pad's, once start_held() knows what the press was
      if (key_held(i)) set(b);
      continue;
    }
    if (held(i)) set(b);
  }
  for (int p = 0; p < 2; ++p) {
    // Rapid fire: pressed while (frames held x rate x 2 / 60) is even.
    for (int r = 0; r < 4; ++r) {
      const int i = bind_index(p, static_cast<Act>(static_cast<int>(Act::kRapidA) + r));
      int &frames = rapid_frames_[static_cast<size_t>(p)][static_cast<size_t>(r)];
      if (!live || !held(i)) {
        frames = 0;
        continue;
      }
      const int rate = std::clamp(controls_.bind[static_cast<size_t>(i)].rate, 1, kRapidFrameRate / 2);
      ibara::Button b;
      if (board_button(i, b) && (frames * rate * 2 / kRapidFrameRate) % 2 == 0) set(b);
      ++frames;
    }
    // Free play: Start becomes a coin, then Start.
    const B start = p == 0 ? B::start1 : B::start2, coin = p == 0 ? B::coin1 : B::coin2;
    const bool down = on[static_cast<size_t>(start)];
    int &at = free_play_at_[static_cast<size_t>(p)];
    if (!controls_.free_play) {
      at = -1;
    } else {
      if (down && !start_was_[static_cast<size_t>(p)] && at < 0) at = 0;
      if (at >= 0) {
        on[static_cast<size_t>(start)] = at >= kFreeStartAt && at < kFreeStartAt + kFreeStartFrames;
        if (at < kFreeCoinFrames) set(coin);
        if (++at >= kFreeStartAt + kFreeStartFrames) at = -1;
      }
    }
    start_was_[static_cast<size_t>(p)] = down;
  }
  for (size_t i = 0; i < on.size(); ++i) m.set_button(static_cast<B>(i), on[i] || forced_[i]);
}

std::string Input::pad_name(int player) const {
  SDL_Gamepad *p = pad(player);
  if (!p) return {};
  const char *n = SDL_GetGamepadName(p);
  return n ? n : "";
}

SDL_GamepadType Input::pad_type(int player) const {
  SDL_Gamepad *p = pad(player);
  return p ? SDL_GetGamepadType(p) : SDL_GAMEPAD_TYPE_UNKNOWN;
}

std::string Input::pad_name() const {
  for (int p = 0; p < 2; ++p)
    if (pad(p)) return pad_name(p);
  return {};
}

int Input::player_of_pad(SDL_JoystickID id) const {
  for (int p = 0; p < 2; ++p)
    if (players_[static_cast<size_t>(p)].pad && players_[static_cast<size_t>(p)].id == id) return p;
  return -1;
}

}  // namespace rg
