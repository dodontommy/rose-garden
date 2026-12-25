#include "controls.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "strings.h"

namespace rg {
namespace {

using B = ibara::Button;

const char *const kActNames[kActs] = {"up",    "down", "left", "right", "shot",        "bomb",        "c",
                                      "d",     "start", "coin", "rapid_shot", "rapid_bomb", "rapid_c", "rapid_d"};
const char *const kSysNames[kSystems] = {"service",     "test",          "pause",      "fast_forward",
                                         "slow_motion", "frame_advance", "screenshot", "clip",
                                         "rank_story",  "practice_again"};

bool has(const std::vector<std::string> &v, const std::string &s) { return std::find(v.begin(), v.end(), s) != v.end(); }

}  // namespace

Binding default_binding(int i) {
  Binding b;
  if (is_system(i)) {
    switch (static_cast<Sys>(i - 2 * kActs)) {
      case Sys::kService: b = {{"9"}, {"leftstick"}}; break;
      case Sys::kTest: b = {{"F2"}, {}}; break;
      case Sys::kPause: b = {{"Escape"}, {"guide", "rightstick"}}; break;
      case Sys::kFastForward: b = {{"Insert"}, {}}; break;
      case Sys::kSlowMotion: b = {{"Delete"}, {}}; break;
      case Sys::kFrameAdvance: b = {{"End"}, {}}; break;
      case Sys::kScreenshot: b = {{"F12"}, {"misc1"}}; break;
      // F9, and a PlayStation pad's touchpad pressed in (an Xbox pad has no button left free in play: the player binds
      // one on the Controls page).
      case Sys::kClip: b = {{"F9"}, {"touchpad"}}; break;
      case Sys::kRankStory: b = {{"Tab"}, {"leftshoulder"}}; break;
      case Sys::kPracticeAgain: b = {{"F5"}, {"lefttrigger"}}; break;  // LB is the rank story's
      case Sys::kCount: break;
    }
    return b;
  }
  // Player 1 as MAME has it (arrows, Z X C V, Left Ctrl and Space too, 1 start, 5 coin); player 2 on R F D G,
  // A S Q W, 2 and 6. Both players' pads alike: d-pad or left stick, the four face buttons, Start, Back.
  const bool p1 = player_of(i) == 0;
  switch (act_of(i)) {
    case Act::kUp: b = {{p1 ? "Up" : "R"}, {"dpup", "lefty-"}}; break;
    case Act::kDown: b = {{p1 ? "Down" : "F"}, {"dpdown", "lefty+"}}; break;
    case Act::kLeft: b = {{p1 ? "Left" : "D"}, {"dpleft", "leftx-"}}; break;
    case Act::kRight: b = {{p1 ? "Right" : "G"}, {"dpright", "leftx+"}}; break;
    case Act::kA: b = {p1 ? std::vector<std::string>{"Z", "Left Ctrl"} : std::vector<std::string>{"A"}, {"a"}}; break;
    case Act::kB: b = {{p1 ? "X" : "S"}, {"b"}}; break;
    case Act::kC: b = {p1 ? std::vector<std::string>{"C", "Space"} : std::vector<std::string>{"Q"}, {"x"}}; break;
    case Act::kD: b = {{p1 ? "V" : "W"}, {"y"}}; break;
    case Act::kStart: b = {{p1 ? "1" : "2"}, {"start"}}; break;
    case Act::kCoin: b = {{p1 ? "5" : "6"}, {"back"}}; break;
    case Act::kRapidA:
      b.pad = {"rightshoulder"};
      if (p1) b.keys = {"Left Shift"};
      break;
    default: break;
  }
  if (is_rapid(i)) b.rate = kDefaultRate;
  return b;
}

Controls default_controls() {
  Controls c;
  for (int i = 0; i < kBinds; ++i) c.bind[static_cast<size_t>(i)] = default_binding(i);
  return c;
}

std::string bind_key(int i) {
  if (is_system(i)) return kSysNames[i - 2 * kActs];
  return std::string(player_of(i) == 0 ? "p1_" : "p2_") + kActNames[i % kActs];
}

bool board_button(int i, ibara::Button &out) {
  if (is_system(i)) {
    const Sys s = static_cast<Sys>(i - 2 * kActs);
    if (s == Sys::kService) out = B::service1;
    if (s == Sys::kTest) out = B::test;
    return s == Sys::kService || s == Sys::kTest;
  }
  const bool p1 = player_of(i) == 0;
  int a = static_cast<int>(act_of(i));
  if (a >= static_cast<int>(Act::kRapidA)) a -= static_cast<int>(Act::kRapidA) - static_cast<int>(Act::kA);
  switch (static_cast<Act>(a)) {
    case Act::kStart: out = p1 ? B::start1 : B::start2; return true;
    case Act::kCoin: out = p1 ? B::coin1 : B::coin2; return true;
    default:
      // up, down, left, right, b1-b4 in the order of ibara::Button.
      out = static_cast<B>(static_cast<int>(p1 ? B::p1_up : B::p2_up) + a);
      return true;
  }
}

bool reserved_key(const std::string &name) { return name == "Escape" || name == "F11"; }
bool reserved_pad(const std::string &name) { return name == "guide"; }

namespace {

// Bindings i and j hold `name` in the same place: a key anywhere, a pad input on the same pad.
bool clash(const Controls &c, int i, int j, const std::string &name, int column) {
  if (j == i) return false;
  if (column == 0 ? reserved_key(name) : reserved_pad(name)) return false;
  if (column == 1 && !is_system(i) && !is_system(j) && player_of(i) != player_of(j)) return false;  // another pad
  const Binding &other = c.bind[static_cast<size_t>(j)];
  return has(column == 0 ? other.keys : other.pad, name);
}

}  // namespace

std::vector<int> conflicts(const Controls &c, int i, int column) {
  std::vector<int> out;
  const Binding &me = c.bind[static_cast<size_t>(i)];
  for (int j = 0; j < kBinds; ++j)
    for (const std::string &s : column == 0 ? me.keys : me.pad)
      if (clash(c, i, j, s, column)) {
        out.push_back(j);
        break;
      }
  return out;
}

bool shared_input(const Controls &c, int i, const std::string &name, int column) {
  for (int j = 0; j < kBinds; ++j)
    if (clash(c, i, j, name, column)) return true;
  return false;
}

int key_owner(const Controls &c, const std::string &name, int except) {
  for (int j = 0; j < kBinds; ++j)
    if (j != except && has(c.bind[static_cast<size_t>(j)].keys, name)) return j;
  return -1;
}

int pad_owner(const Controls &c, const std::string &name, int except) {
  for (int j = 0; j < kBinds; ++j)
    if (j != except && has(c.bind[static_cast<size_t>(j)].pad, name)) return j;
  return -1;
}

std::string key_label(const std::string &n) {
  if (n == "Escape") return "Esc";
  if (n == "Return") return "Enter";
  for (const char *side : {"Left ", "Right "})
    if (n.rfind(side, 0) == 0 && n.size() > std::char_traits<char>::length(side) &&
        (n.find("Ctrl") != std::string::npos || n.find("Shift") != std::string::npos ||
         n.find("Alt") != std::string::npos || n.find("GUI") != std::string::npos))
      return std::string(side[0] == 'L' ? "L " : "R ") + n.substr(std::char_traits<char>::length(side));
  if (n.rfind("Keypad ", 0) == 0) return "Num " + n.substr(7);
  return n;
}

std::string pad_label(const std::string &name) {
  // The names printed on the pads stay as they are; the directions are words, in the language in use.
  static const struct {
    const char *name, *label;
  } kLabels[] = {
      {"a", "A"},           {"b", "B"},           {"x", "X"},           {"y", "Y"},
      {"back", "Back"},     {"guide", "Guide"},   {"start", "Start"},   {"leftstick", "L3"},
      {"rightstick", "R3"}, {"leftshoulder", "LB"}, {"rightshoulder", "RB"}, {"lefttrigger", "LT"},
      {"righttrigger", "RT"},
  };
  static const struct {
    const char *name;
    S label;
  } kWords[] = {
      {"dpup", S::kPadDpadUp},   {"dpdown", S::kPadDpadDown}, {"dpleft", S::kPadDpadLeft},
      {"dpright", S::kPadDpadRight}, {"misc1", S::kPadShare}, {"touchpad", S::kPadTouchpad},
      {"leftx-", S::kPadLsLeft}, {"leftx+", S::kPadLsRight},  {"lefty-", S::kPadLsUp},
      {"lefty+", S::kPadLsDown}, {"rightx-", S::kPadRsLeft},  {"rightx+", S::kPadRsRight},
      {"righty-", S::kPadRsUp},  {"righty+", S::kPadRsDown},
  };
  for (const auto &l : kLabels)
    if (name == l.name) return l.label;
  for (const auto &l : kWords)
    if (name == l.name) return tr(l.label);
  if (name.rfind("paddle", 0) == 0) return "P" + name.substr(6);
  if (name.rfind("misc", 0) == 0) return "Misc " + name.substr(4);
  std::string s = name;
  if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
  return s;
}

}  // namespace rg
