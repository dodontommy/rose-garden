// What the player binds (docs/spec/app.md, "Controls"): for each of the two players the board's buttons and a
// rapid-fire button for each of the four, and for the cabinet and the program the service coin, the test switch, the
// pause menu, fast-forward, slow motion, frame advance, the screenshot and the clip (the last moments saved as a video,
// app_clips.cpp). Each has up to two keys and up to two pad inputs; settings.toml keeps them by SDL's names.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "machine.h"

namespace rg {

// A player's actions.
enum class Act : uint8_t { kUp, kDown, kLeft, kRight, kA, kB, kC, kD, kStart, kCoin, kRapidA, kRapidB, kRapidC,
                           kRapidD, kCount };
// The cabinet's and the program's.
// kRankStory: the rank's story of the credit just ended, from the note shown at its game over (app_rank.cpp).
// kPracticeAgain: in practice (practice_view.h), back to where the try began.
enum class Sys : uint8_t { kService, kTest, kPause, kFastForward, kSlowMotion, kFrameAdvance, kScreenshot, kClip,
                           kRankStory, kPracticeAgain, kCount };

constexpr int kActs = static_cast<int>(Act::kCount);
constexpr int kSystems = static_cast<int>(Sys::kCount);
constexpr int kBinds = 2 * kActs + kSystems;  // every binding: player 1's, player 2's, then the system's

constexpr int bind_index(int player, Act a) { return player * kActs + static_cast<int>(a); }
constexpr int bind_index(Sys s) { return 2 * kActs + static_cast<int>(s); }
constexpr bool is_system(int i) { return i >= 2 * kActs; }
constexpr int player_of(int i) { return is_system(i) ? -1 : i / kActs; }
constexpr Act act_of(int i) { return static_cast<Act>(i % kActs); }
constexpr bool is_rapid(int i) { return !is_system(i) && act_of(i) >= Act::kRapidA; }

struct Binding {
  std::vector<std::string> keys;  // SDL's scancode names (SDL_GetScancodeName)
  // Pad inputs: SDL's button names (SDL_GetGamepadStringForButton), a stick's axis with the direction it leans
  // ("lefty-" is the left stick up), or a trigger ("righttrigger").
  std::vector<std::string> pad;
  int rate = 0;  // a rapid-fire button's presses a second
  bool operator==(const Binding &) const = default;
};

struct Controls {
  std::array<Binding, kBinds> bind;
  bool free_play = false;  // Start puts a coin in first
  bool hold_start_pause = true;  // player 1's pad Start held for a second opens the pause menu
  // The pad each player chose (by SDL's GUID, written when the players' pads are swapped): it takes that player's
  // place whenever it is plugged in. Empty: the first pad plugged in is player 1's.
  std::array<std::string, 2> pad_guid;
  bool operator==(const Controls &) const = default;
};

constexpr size_t kMaxInputs = 2;  // keys, and pad inputs, a binding holds
constexpr int kRates[] = {5, 6, 8, 10, 12, 15, 20, 30};
constexpr int kDefaultRate = 15;
// The rate the game sees: one press every 60 / rate of the board's frames (findings.md).
constexpr int kRapidFrameRate = 60;

Controls default_controls();
// The defaults of one binding.
Binding default_binding(int i);

// The name a binding has in settings.toml: "p1_shot", "p2_rapid_c", "service", "fast_forward".
std::string bind_key(int i);

// The board's button a binding presses: a direction, a button, start, coin; a rapid button's own button; the
// service coin and the test switch. False for the program's own (pause, fast-forward, screenshot).
bool board_button(int i, ibara::Button &out);

// Inputs kept for the menus, never bound: Esc (it cancels a binding and always opens the menu in play), F11 (full
// screen), and a pad's Guide button (the menu).
bool reserved_key(const std::string &name);
bool reserved_pad(const std::string &name);

// The other bindings that hold any of binding i's keys, or (column 1) its pad inputs. Pad inputs clash on the same
// pad: within a player's bindings, or with the system's (which every pad has).
std::vector<int> conflicts(const Controls &c, int i, int column);
// Whether another binding than i holds the input `name` (a key in column 0, a pad input in column 1) where it clashes.
bool shared_input(const Controls &c, int i, const std::string &name, int column);
// The first binding other than `except` that holds key `name` (or -1).
int key_owner(const Controls &c, const std::string &name, int except = -1);
// The first binding other than `except` that holds pad input `name` on any pad (or -1).
int pad_owner(const Controls &c, const std::string &name, int except = -1);

// How a key or a pad input is written on screen: "L Ctrl", "Esc", "A", "LS Up", "RT".
std::string key_label(const std::string &sdl_name);
std::string pad_label(const std::string &name);

}  // namespace rg
