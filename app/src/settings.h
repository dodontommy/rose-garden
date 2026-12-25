// settings.toml in the data folder: every setting is read from it at start and written to it when it changes
// (docs/spec/app.md, "--data"). Global, with a [game.<id>] table for what a game keeps of its own.
#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "controls.h"
#include "strings.h"

namespace rg {

// How the picture is scaled to the screen (docs/spec/app.md, "The game on screen").
enum class Scaling { kFit, kInteger, kStretch };
// The monitor filter: none, the board's scanlines, or an arcade monitor's lines, mask and glow.
enum class Filter { kOff, kScanlines, kCrt };
enum class WindowMode { kWindowed, kBorderless, kExclusive };
// What fills the screen beside the playfield.
enum class SidePanels { kOff, kPlain, kArt };
// The marks over the enemy bullets (bullet_view.h): none, a ring round each, or each in one strong colour.
enum class EnemyBullets { kOff, kOutline, kColour };
// The gadgets beside the playfield (gadgets.h): none, small panels, or full ones.
enum class GadgetLayout { kOff, kCompact, kFull };
// Where one of the play gadgets (gadgets.h, kPlayGadgets) sits: not shown, left or right of the game.
enum class GadgetPlace { kOff, kLeft, kRight };
// The ghost beside the player's run (ghost.h, ghost_view.h): none, the best straight run kept of the game, or a ghost
// file the player chose (kept as {data}/<game id>/ghost.ghost).
enum class GhostChoice { kOff, kBest, kFile };

// The screen the game is on (displays.h): Automatic (where the system puts it), or one screen, remembered by what
// survives a restart: its name, its size in pixels and its place on the desktop.
struct ScreenChoice {
  bool automatic = true;
  std::string name;
  int w = 0, h = 0;
  int x = 0, y = 0;
  // How many screens had its name when it was chosen: of two alike, the one left when the other is gone is not it.
  int same_name = 0;
  bool operator==(const ScreenChoice &) const = default;
};

struct Settings {
  // [general]
  std::string language = "auto";  // "auto" (the system's) or a language file's code: "en", "ja"
  bool first_run_done = false;  // the first-start guide is shown once
  std::string last_game = "ibara";
  bool practice_told = false;  // the Practice page has said, once, that a practice credit is Casual
  // The replay board: the first Share has said what is sent and that it is public, and the player said yes; the name
  // their runs went to the board as (printable ASCII, board_name_ok), offered again at the next share.
  bool share_told = false;
  std::string share_name;
  // [display]
  int rotation = 0;  // 0, 90, 180, 270: how far the picture is turned clockwise for a turned monitor
  Scaling scaling = Scaling::kFit;
  bool smoothing = false;  // sharp pixels by default
  Filter filter = Filter::kOff;
  int filter_strength = 60;  // percent, 10 to 100 in tens
  int brightness = 100;      // percent, 50 to 150 in fives
  WindowMode window = WindowMode::kBorderless;
  ScreenChoice screen;  // Automatic by default
  bool vsync = true;
  SidePanels side_panels = SidePanels::kArt;
  // The player's, for every game whose bullets are told apart (bullets.h, bullet_layout); off by default.
  EnemyBullets enemy_bullets = EnemyBullets::kOff;
  // [gadgets]: the layout, and each gadget on or off and its side (0 left, 1 right).
  GadgetLayout gadget_layout = GadgetLayout::kFull;
  bool gadget_speed = true, gadget_inputs = true;
  int gadget_speed_side = 0, gadget_inputs_side = 1;
  // The play gadgets, each off or on a side. One choice for the games that have it (gadgets.h says which do).
  GadgetPlace gadget_rank = GadgetPlace::kLeft, gadget_bombs = GadgetPlace::kLeft;
  GadgetPlace gadget_power = GadgetPlace::kLeft, gadget_shield = GadgetPlace::kLeft;
  GadgetPlace gadget_medal = GadgetPlace::kRight, gadget_items = GadgetPlace::kRight;
  GadgetPlace gadget_lives = GadgetPlace::kRight;
  GadgetPlace gadget_boss = GadgetPlace::kRight, gadget_pace = GadgetPlace::kRight;
  // The gadgets' own screen (gadget_screen.h): `automatic` means "With the game" (beside it, the default); else a
  // screen remembered as the game's is, where a second window shows them all as a dashboard.
  ScreenChoice gadget_screen;
  // [game]: the CPU's cache timing (on), or MAME's interpreter timing; a new board takes it at power-on.
  bool cpu_cache_timing = true;
  // [game] cpu_engine: "auto" (the recompiler where the system gives it executable memory, else the interpreter) or
  // "interpreter". No menu entry: About says which runs.
  bool cpu_engine_auto = true;
  // [game] run_ahead: the frames the board runs ahead of what it shows (app/src/pacing.h, runner/run_ahead.h): 0
  // (off), 1 or 2. The game is the same either way; only how soon it is seen and heard changes.
  int run_ahead = 0;
  // [game] ghost: "off", "best" or "file". One choice for every game; each game's file is its own (ghost_name).
  GhostChoice ghost = GhostChoice::kOff;
  // [sound]
  int master_volume = 80;  // percent
  int latency_ms = 50;     // the sound kept queued: 30, 50, 80 or 120
  bool interface_sounds = true;
  // [clips]: how far back the clip button reaches, in seconds (one of kClipLengths), and the most a clip may weigh (an
  // index into kClipSizes: the best picture, 25 MB, or 10 MB, what a free Discord account posts). GUESS: Discord's free
  // limit is 10 MB (as last read; not checked here).
  int clip_seconds = 30;
  int clip_size = 0;
  static constexpr int kClipLengths[3] = {15, 30, 60};
  static constexpr unsigned long long kClipSizes[3] = {0, 25'000'000, 10'000'000};  // ClipRequest::max_bytes
  // [controls]: every binding by SDL's names (controls.h), rapid fire's rates, free play, the players' pads.
  Controls controls = default_controls();
  // [updates]: whether to ask GitHub for a newer release at start, and the version the player chose to skip.
  bool check_updates = true;
  std::string skipped_version;
  // [game.<id>]: where each game's ROM set is, as last chosen or given by --game (UTF-8). No entry: none.
  std::map<std::string, std::string> rom_set;
  // [game.<id>]: each game's own volume, percent (50 to 150 in fives), over the master volume. No entry: 100.
  std::map<std::string, int> game_volume;
  int volume_of(const std::string &id) const {
    const auto it = game_volume.find(id);
    return it == game_volume.end() ? 100 : it->second;
  }
  // [game.<id>] ghost_file: the name of the ghost file the player chose for the game (UTF-8, its file name as it was;
  // the file itself is kept as {data}/<game id>/ghost.ghost). No entry: none chosen.
  std::map<std::string, std::string> ghost_name;
  // [menu]: where the player was
  int title_index = 0;
  int settings_tab = 1;

  bool fullscreen() const { return window != WindowMode::kWindowed; }

  static constexpr int kLatencies[4] = {30, 50, 80, 120};
};

// The words settings.toml keeps for each choice, in the order of its enum (or false, true). The file is read and
// written with these, and RecompLauncher's page for the game (recomplauncher.json `settings`, launcher_page.h) offers
// the same, which its self-test holds against these.
inline constexpr const char *kWindowValues[3] = {"window", "borderless", "exclusive"};
inline constexpr const char *kScalingValues[3] = {"fit", "integer", "stretch"};
inline constexpr const char *kFilterValues[3] = {"off", "scanlines", "crt"};
inline constexpr const char *kPanelValues[3] = {"off", "plain", "art"};
inline constexpr const char *kBulletValues[3] = {"off", "outline", "colour"};
inline constexpr const char *kLayoutValues[3] = {"off", "compact", "full"};
inline constexpr const char *kGhostValues[3] = {"off", "best", "file"};
inline constexpr const char *kCpuTimingValues[2] = {"interpreter", "cache"};  // Settings::cpu_cache_timing false, true
inline constexpr const char *kCpuEngineValues[2] = {"interpreter", "auto"};   // Settings::cpu_engine_auto false, true

// A number set on a slider: its least and greatest value and the step the Settings page moves it by.
struct SettingRange {
  int lo, hi, step;
};
inline constexpr SettingRange kFilterStrengthRange{10, 100, 10};
inline constexpr SettingRange kBrightnessRange{50, 150, 5};
inline constexpr SettingRange kMasterVolumeRange{0, 100, 5};
inline constexpr SettingRange kGameVolumeRange{50, 150, 5};

std::filesystem::path settings_path(const std::filesystem::path &data_dir);

// Reads settings.toml. A missing file gives the defaults; an unreadable line is skipped and named in `warning`.
// What another program (RecompLauncher's page, a person) wrote there is read as well: CRLF line ends, a UTF-8 byte
// order mark, a table's name in quotes, a key given with its table (display.window = ...) outside any table, a literal
// string ('...'), a whole number written with a fraction (100.0); a number out of range is brought to the nearest the
// program offers, an unknown word leaves the default.
Settings load_settings(const std::filesystem::path &data_dir, std::string &warning);

// Writes it whole, through a temporary file. Returns an error text, or an empty string.
std::string save_settings(const std::filesystem::path &data_dir, const Settings &s);

// The same two without the file: settings.toml's text read (`bad_lines`: the numbers of the lines that could not be
// read), and the text written.
Settings settings_from_text(const std::string &text, std::vector<int> &bad_lines);
std::string settings_text(const Settings &s);

}  // namespace rg
