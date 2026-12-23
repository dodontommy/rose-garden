// The screens the game can be on (Settings > Display > Screen): the list of screens connected, read through one small
// interface (the system's, or a made-up set for the self-test, whose window never shows or moves on a real screen),
// numbered from left to right; the screen the player chose, remembered by what survives a restart (its name, size and
// place, never SDL's number of the moment) and found again among those connected; and what the window is asked to be
// on it in each window mode.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "settings.h"

namespace rg {

// After the game moves to the screen chosen, the seconds the player has to keep it before it goes back by itself.
constexpr float kKeepScreenSeconds = 10.0f;

// A screen connected now.
struct ScreenInfo {
  SDL_DisplayID id = 0;  // SDL's number for it while it stays connected (not kept across starts)
  std::string name;      // as the system names it (UTF-8), or empty
  SDL_Rect bounds{};     // its place and size on the desktop, in the window system's coordinates
  SDL_Rect usable{};     // the same less the task bar and docks
  int mode_w = 0, mode_h = 0;  // its desktop mode, as SDL gives it
  float density = 1;           // pixels a coordinate (2 on a Mac's Retina screen)
  float scale = 1;             // the system's scale for its contents (1.5: 150%)
  float refresh = 0;           // Hz, 0 when not said
  bool primary = false;        // the system's main screen
  int pixel_w() const { return static_cast<int>(static_cast<float>(mode_w) * density + 0.5f); }
  int pixel_h() const { return static_cast<int>(static_cast<float>(mode_h) * density + 0.5f); }
};

// Where the list of screens comes from.
class ScreenList {
 public:
  virtual ~ScreenList() = default;
  // Every screen connected now, in any order.
  virtual std::vector<ScreenInfo> read() const = 0;
  // A made-up set: the program asks for windows on these but never makes one (the self-test).
  virtual bool made_up() const { return true; }
};

// The system's screens, through SDL.
const ScreenList &system_screens();

// A made-up set, changed by its owner while the program runs (a screen plugged in or pulled out).
class MadeUpScreens : public ScreenList {
 public:
  std::vector<ScreenInfo> set;
  std::vector<ScreenInfo> read() const override { return set; }
};

// The screens connected now, numbered from left to right (then top to bottom): screen n is out[n - 1].
std::vector<ScreenInfo> numbered_screens(const ScreenList &list);

// The screen next to `from` (an index into `screens`) in the direction (dx, dy), one of them -1 or 1 and the other 0,
// as the screens stand on the desk: of those whose middle lies that way, the nearest, one straight that way before one
// off to the side. Where none lies that way, up and left give the one numbered before it, down and right the one after
// (screens side by side still answer up and down). -1: none. `from` not a screen: the first.
int screen_toward(const std::vector<ScreenInfo> &screens, int from, int dx, int dy);
// The screen stands upright (taller than wide).
inline bool stands_upright(const ScreenInfo &s) { return s.bounds.h > s.bounds.w; }

// The screen `choice` names among `screens` (numbered_screens), or -1: Automatic, or that screen not connected. Found
// by its name; two of the same name are told apart by their place (the nearest), then their size. When fewer of that
// name are connected than when it was chosen, only one at the place remembered is it: the one left may be its twin.
int find_screen(const ScreenChoice &choice, const std::vector<ScreenInfo> &screens);
// The choice that names `s`, one of `screens` (how many there have its name is remembered too).
ScreenChoice choice_of(const ScreenInfo &s, const std::vector<ScreenInfo> &screens);

// How a screen is named on the Display page and in the log: "2: LG ULTRAGEAR, 2560 x 1440" (`number` from 1).
std::string screen_label(int number, const ScreenInfo &s);
// A remembered screen not connected: "LG ULTRAGEAR (not connected)".
std::string missing_label(const ScreenChoice &c);
// The same for the log, in English and with the place: "2: LG ULTRAGEAR, 2560 x 1440 at 2560,0".
std::string screen_log(int number, const ScreenInfo &s);

// What the window is asked to be: its mode, the screen it is on (0: where the system puts it) and, for a window, its
// place and size; for full screen, the screen's bounds; for exclusive, the display mode wanted.
struct WindowAsk {
  WindowMode mode = WindowMode::kBorderless;
  SDL_DisplayID display = 0;
  int number = 0;     // the screen's number (numbered_screens), 0 for none
  SDL_Rect rect{};    // a window: where and how large; full screen: the screen's bounds
  int mode_w = 0, mode_h = 0;
  float refresh = 0;  // exclusive: the display mode asked for (the screen's own size and refresh)
  std::string why;    // "start", "choice", "mode", "unplugged", "resized", "back"
};

// The size a window on `s` starts at: three quarters of its usable area, at least 960 x 540 where it has room.
SDL_Point window_size_for(const ScreenInfo &s);
// The window on screen `number` (`s`) in `mode`; `cur` is the window's size now (kept for a window when it fits).
WindowAsk plan_window(WindowMode mode, const ScreenInfo &s, int number, SDL_Point cur);

}  // namespace rg
