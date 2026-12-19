#include "input.h"

#include <algorithm>
#include <initializer_list>

namespace rg {
namespace {

using B = ibara::Button;

struct KeyBinding {
  SDL_Scancode key;
  B button;
};

constexpr KeyBinding kKeys[] = {
    {SDL_SCANCODE_UP, B::p1_up},       {SDL_SCANCODE_DOWN, B::p1_down},   {SDL_SCANCODE_LEFT, B::p1_left},
    {SDL_SCANCODE_RIGHT, B::p1_right}, {SDL_SCANCODE_Z, B::p1_b1},        {SDL_SCANCODE_X, B::p1_b2},
    {SDL_SCANCODE_C, B::p1_b3},        {SDL_SCANCODE_V, B::p1_b4},        {SDL_SCANCODE_LCTRL, B::p1_b1},
    {SDL_SCANCODE_SPACE, B::p1_b3},    {SDL_SCANCODE_LSHIFT, B::p1_b4},
    {SDL_SCANCODE_1, B::start1},       {SDL_SCANCODE_5, B::coin1},        {SDL_SCANCODE_R, B::p2_up},
    {SDL_SCANCODE_F, B::p2_down},      {SDL_SCANCODE_D, B::p2_left},      {SDL_SCANCODE_G, B::p2_right},
    {SDL_SCANCODE_A, B::p2_b1},        {SDL_SCANCODE_S, B::p2_b2},        {SDL_SCANCODE_Q, B::p2_b3},
    {SDL_SCANCODE_W, B::p2_b4},        {SDL_SCANCODE_2, B::start2},       {SDL_SCANCODE_6, B::coin2},
    {SDL_SCANCODE_9, B::service1},     {SDL_SCANCODE_F2, B::test},
};

struct PadBinding {
  SDL_GamepadButton pad;
  B p1, p2;
};

constexpr PadBinding kPadButtons[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, B::p1_up, B::p2_up},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, B::p1_down, B::p2_down},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, B::p1_left, B::p2_left},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, B::p1_right, B::p2_right},
    {SDL_GAMEPAD_BUTTON_SOUTH, B::p1_b1, B::p2_b1},
    {SDL_GAMEPAD_BUTTON_EAST, B::p1_b2, B::p2_b2},
    {SDL_GAMEPAD_BUTTON_WEST, B::p1_b3, B::p2_b3},
    {SDL_GAMEPAD_BUTTON_NORTH, B::p1_b4, B::p2_b4},
    {SDL_GAMEPAD_BUTTON_START, B::start1, B::start2},
    {SDL_GAMEPAD_BUTTON_BACK, B::coin1, B::coin2},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, B::service1, B::service1},
};

// How far a stick must lean to press a direction: half its travel.
constexpr Sint16 kStickThreshold = 16384;

}  // namespace

void Input::close() {
  for (Slot &s : players_)
    if (s.pad) SDL_CloseGamepad(s.pad);
  for (SDL_Gamepad *p : extra_) SDL_CloseGamepad(p);
  players_ = {};
  extra_.clear();
}

void Input::add_pad(SDL_JoystickID id) {
  for (const Slot &s : players_)
    if (s.pad && s.id == id) return;
  if (virtual_only_ && !SDL_IsJoystickVirtual(id)) return;
  SDL_Gamepad *pad = SDL_OpenGamepad(id);
  if (!pad) return;
  for (Slot &s : players_)
    if (!s.pad) {
      s = {id, pad};
      return;
    }
  extra_.push_back(pad);
}

void Input::remove_pad(SDL_JoystickID id) {
  for (Slot &s : players_)
    if (s.pad && s.id == id) {
      SDL_CloseGamepad(s.pad);
      s = {};
      // A pad waiting without a player takes the free slot.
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

bool Input::handle(const SDL_Event &e) {
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      if (e.key.scancode < SDL_SCANCODE_COUNT) keys_[e.key.scancode] = e.type == SDL_EVENT_KEY_DOWN;
      return true;
    case SDL_EVENT_GAMEPAD_ADDED: add_pad(e.gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_REMOVED: remove_pad(e.gdevice.which); return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST: release_keys(); return false;
    default: return false;
  }
}

std::array<bool, static_cast<size_t>(ibara::Button::count)> Input::buttons() const {
  std::array<bool, static_cast<size_t>(B::count)> on{};
  auto press = [&](B b) { on[static_cast<size_t>(b)] = true; };
  for (const KeyBinding &k : kKeys)
    if (keys_[k.key]) press(k.button);
  for (int player = 0; player < 2; ++player) {
    SDL_Gamepad *pad = players_[player].pad;
    if (!pad) continue;
    for (const PadBinding &p : kPadButtons)
      if (SDL_GetGamepadButton(pad, p.pad)) press(player == 0 ? p.p1 : p.p2);
    const Sint16 x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    const Sint16 y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    if (y < -kStickThreshold) press(player == 0 ? B::p1_up : B::p2_up);
    if (y > kStickThreshold) press(player == 0 ? B::p1_down : B::p2_down);
    if (x < -kStickThreshold) press(player == 0 ? B::p1_left : B::p2_left);
    if (x > kStickThreshold) press(player == 0 ? B::p1_right : B::p2_right);
  }
  return on;
}

void Input::apply(ibara::Machine &m, bool live) const {
  std::array<bool, static_cast<size_t>(B::count)> on{};
  if (live) on = buttons();
  for (size_t i = 0; i < on.size(); ++i) m.set_button(static_cast<B>(i), on[i] || forced_[i]);
}

bool Input::key_in_use(SDL_Scancode sc) {
  if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_F11) return true;  // the menu, and full screen
  for (const KeyBinding &k : kKeys)
    if (k.key == sc) return true;
  return false;
}

bool Input::pad_in_use(SDL_GamepadButton b) {
  // The guide button and the right stick's click open the menu (app.cpp).
  if (b == SDL_GAMEPAD_BUTTON_GUIDE || b == SDL_GAMEPAD_BUTTON_RIGHT_STICK) return true;
  for (const PadBinding &p : kPadButtons)
    if (p.pad == b) return true;
  return false;
}

std::string Input::pad_name() const {
  for (const Slot &s : players_)
    if (s.pad) {
      const char *n = SDL_GetGamepadName(s.pad);
      return n ? n : "";
    }
  return {};
}

}  // namespace rg
