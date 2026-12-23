// RoseGarden.exe: the window, the loop, the menus and the machine in them (docs/spec/app.md).
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "achievements.h"
#include "art.h"
#include "audio.h"
#include "card_art.h"
#include "data_dir.h"
#include "displays.h"
#include "draw.h"
#include "gadgets.h"
#include "games.h"
#include "hud.h"
#include "input.h"
#include "machine.h"
#include "replay.h"
#include "romset.h"
#include "screen.h"
#include "screens.h"
#include "settings.h"
#include "states.h"
#include "text.h"
#include "ui.h"
#include "update.h"

namespace rg {

// What the self-test's starts share (app_selftest.cpp): the steps reported so far and what one start leaves for the
// next to check.
struct SelftestLog {
  struct Step {
    std::string name;
    bool ok = false;
    std::string shot;  // file name in OUT, or empty
    std::string note;
  };
  std::filesystem::path out;
  std::vector<Step> steps;
  // Why a start could not begin: no window, no renderer, no SDL (App::init_sdl). The first one is kept; the self-test
  // then ends non-zero and prints it, so a run that tested nothing never looks well.
  std::string start_error;
  std::optional<Eeprom> saved_at_exit;  // the EEPROM the first start saved as it ended
  int volume_written = -1;              // the master volume the first start set and wrote
  bool first_start_per_game = false;    // its EEPROM in <data>/ibara/saves and not in <data>/saves
  // rebind-persists: what the first start saw of its rebinding in play (the second start reads it back).
  bool rebind_drives_port = false;
  std::string rebind_note;
  // casual-flag: what the first start saw (the second start adds a fresh credit of its own).
  bool casual_after_load = false, casual_before_load = true, casual_replay_marked = false, casual_after_quit = true;
  std::string casual_note;
  std::filesystem::path first_replay;  // the replay the first start's credit left
  bool replays_empty_shown = false;    // the first start showed the empty Replays page before its credit
  // title-games-entry: the first start, which holds one game's set, chose the title menu's Games entry.
  bool one_set_games = false;
  std::string one_set_note;
  std::string start_line;  // start-args-open-select: the command line its start was given
  std::filesystem::path pick_set;  // the set chosen on the no-set screen (the start with no set given)
  // rom-check-rows: the pictures of the screens before a ROM set measured for lines closer than a whole row, the first
  // start's damaged-set and many-problems screens among them (the start with no set given reports the step).
  int rows_pictures = 0, rows_good = 0;
  int rows_closest = -1;  // the least dark between two lines seen, in eighths of a row
  std::string rows_wrong;
  bool rows_damaged = false, rows_many = false;
};

struct Options {
  std::optional<std::filesystem::path> game;
  // --play ID: the game to open at its title menu; --rom ID=PATH: each game's ROM set, by game id (command_line.cpp).
  std::optional<std::string> play;
  std::map<std::string, std::filesystem::path> roms;
  std::filesystem::path data;
  std::optional<std::filesystem::path> selftest;  // OUT folder
  // The self-test runs the program several times in one process (app_selftest.cpp): which start this is.
  int selftest_phase = 0;
  SelftestLog *log = nullptr;
  // --selftest-child WHAT, a hidden option taken only with --selftest: this process is a start the log's self-test
  // (log_selftest.cpp) made, to do WHAT (log-start, crash-fault, crash-terminate, crash-exception).
  std::string selftest_child;
  // The arguments as given, for the log.
  std::vector<std::string> args;
  // The screens the program reads (displays.h): null, the system's (under --selftest, one made-up screen, so no start
  // reads or moves a real one); else the self-test's made-up set, which it changes while the program runs.
  const ScreenList *screens = nullptr;
};

// Returns an error text, or an empty string with `out` filled.
std::string parse_options(int argc, char **argv, Options &out);

// The self-test: every start it makes, then OUT/selftest.json. Returns the exit code.
int run_selftest(const Options &options);
// The group `base`'s one start: Ibara's art cut and kept, for every other group to copy (app_selftest.cpp).
constexpr int kArtSelftestPhase = 50;
// The packaging self-test (selftest_packaging.cpp), after the other starts: --play and --rom as the launcher gives
// them, no game named, the data folder chosen each way. `first`: the folder Ibara's art is copied from rather than
// cut again (the group `base`'s).
void packaging_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The group `release` (selftest_packaging.cpp): the release the build packed, its manifest and files, and its
// program started as the launcher starts it: the zip on Windows, the tarball and the AppImage on Linux. Runs with no
// ROM set too (then each unpacked program is started with none).
void release_selftests(SelftestLog &log, const Options &options);
// Ibara Kuro Black Label's self-test (selftest_blk.cpp), after those: its starts when ROSEGARDEN_SELFTEST_ROMS holds
// ibarablk.zip, else its steps reported skipped.
void blk_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// Pink Sweets' self-test (selftest_pink.cpp), after those: its starts when ROSEGARDEN_SELFTEST_ROMS holds
// pinkswts.zip, else its steps reported skipped.
void pink_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The achievements' starts (ach_selftest.cpp), one a group (`phase`): outside the launcher, then three in the library's
// Test Mode. `first`: the folder Ibara's art is copied from.
void ach_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// The sound's level (loudness_selftest.cpp), after those: a start for each game whose set is at hand.
constexpr int kLoudnessSelftestPhase = 26;
void loudness_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The game select (selftest_select.cpp), last: the launcher's Play on the release itself, the Games entry of each
// game's title menu, and the three cards measured. `first`: the folder Ibara's art is copied from.
constexpr int kStartArgsSelftestPhase = 27, kGamesEntrySelftestPhase = 28, kBadSetSelftestPhase = 29;
void select_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The boss and score pace gadgets (gadgets_versus_selftest.cpp), after the achievements': two starts of Ibara. `first`:
// the folder Ibara's art is copied from. `only`: one of the two.
constexpr int kBossSelftestPhase = 30, kPaceSelftestPhase = 31;
void versus_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int only = 0);
// Each game's own gadgets (games_gadgets_selftest.cpp), after the games' own starts: Ibara's rank gauge, then a start of
// Black Label and one of Pink Sweets where ROSEGARDEN_SELFTEST_ROMS holds the set, else that step reported skipped.
constexpr int kRankGaugeSelftestPhase = 32, kBlkGadgetsSelftestPhase = 33, kPinkGadgetsSelftestPhase = 34;
void games_gadget_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int only = 0);
// Black Label's and Pink Sweets' achievements (games_ach_selftest.cpp): two starts each where ROSEGARDEN_SELFTEST_ROMS
// holds the set (and one more of Pink Sweets, for its endless ships), else its step reported skipped. `only`: the start,
// a group each.
constexpr int kBlkAchPlainSelftestPhase = 35, kBlkAchSelftestPhase = 36, kPinkAchPlainSelftestPhase = 37,
              kPinkAchSelftestPhase = 38, kPinkAchSixSelftestPhase = 39;
void games_ach_selftests(SelftestLog &log, const Options &options, int only);
// The launcher's session (ach_session_selftest.cpp), after those: started for one game with RL_SESSION naming a pipe the
// self-test serves as the launcher, or with no game named (`phase`: which start, a group each); where
// ROSEGARDEN_SELFTEST_ROMS holds the other games' sets, else its steps reported skipped. `first`: the folder Ibara's art
// is copied from.
constexpr int kSessionSelftestFirst = 42, kSessionSelftestLast = 45;
void session_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// zip-in-zip (selftest_zip.cpp), after the game select's: the self-test's own set wrapped in a zip or a folder, dropped
// on the no-set screen, then each loaded again on a start of its own from settings.toml. `first`: the folder Ibara's
// art is copied from.
constexpr int kZipSelftestPhase = 40, kZipAgainSelftestPhase = 41;
void zip_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The drop order's panel (drop_selftest.cpp), a group for each of these: a credit to stage 1's boss of Ibara, of Black
// Label and of Pink Sweets (each other game's where ROSEGARDEN_SELFTEST_ROMS holds its set, else its step reported
// skipped), and a start for each game's owner's replay where one is found (else that game reported skipped). `phase`:
// which. `first`: the folder Ibara's art is copied from (the group `base`'s; the other games' from their groups' folders).
constexpr int kDropIbaraSelftestPhase = 46, kDropReplaySelftestPhase = 47, kDropBlkSelftestPhase = 48,
              kDropPinkSelftestPhase = 49;
void drop_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// The CPU engines (engine_selftest.cpp): the group `engine-same` (each game's credit on the interpreter and on the
// recompiler, the machine alone, no start) and the group `engine-fallback` (three starts: executable memory refused,
// not refused, and cpu_engine = "interpreter"; phases 51 to 53). `first`: the folder Ibara's art is copied from.
void engine_same_selftests(SelftestLog &log, const Options &options);
void engine_fallback_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The screen picker (selftest_screens.cpp), the group `screen-picker`: two starts on made-up screens (their window stays
// hidden and is only asked for): one on a remembered screen of two of the same name, with the Screen row, choices kept,
// answered and run out, every window mode, a credit whose screen is pulled out and one whose size changes; then one
// whose remembered screen is not connected. `first`: the folder Ibara's art is copied from.
constexpr int kScreenSelftestPhase = 60, kScreenMissingSelftestPhase = 61;
void screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The upright screen (selftest_tall.cpp), the groups `tall`, `tall-blk` and `tall-pink`: a start of each game on a
// display taller than wide, every page and the game with its gadgets measured (`phase`: which game's). `first`: the
// folder Ibara's art is copied from; the other games' come from their groups' folders.
constexpr int kTallSelftestPhase = 70, kTallBlkSelftestPhase = 71, kTallPinkSelftestPhase = 72;
void tall_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// This process was started by the release-zip-contents step, from the unpacked release, for one start of its own.
bool selftest_release_child();
// This process was started by the portable-paths step (selftest_packaging.cpp), from another working folder and with
// no ROM set, for one start of its own (this phase) that reports where its files are. Far from the other phases'
// numbers (the next-drop steps' are 46 to 49, the art's 50), which other tasks add to one after another.
constexpr int kPathsSelftestPhase = 90;
bool selftest_paths_child();
// The log file's self-test (log_selftest.cpp): the group `log` (`crash` false: log-start, log-rom-refused, log-kept,
// log-no-folder) or `log-crash`. Its starts: to the first picture and out (kLogSelftestPhase), the same with a data
// folder that cannot be written (kLogNoFolderSelftestPhase).
constexpr int kLogSelftestPhase = 91, kLogNoFolderSelftestPhase = 92;
void log_selftests(SelftestLog &log, const Options &options, bool crash);
// This process is a start the log's self-test made (--selftest-child): its one start. Returns its exit code.
int log_selftest_child(SelftestLog &log, const Options &options);

class App {
 public:
  explicit App(Options options);
  App(const App &) = delete;
  App &operator=(const App &) = delete;
  ~App();

  // Runs until the player quits. Returns the process's exit code.
  int run();

  static constexpr int kGameWidth = ibara::Machine::kScreenHeight;  // upright: 240 x 320
  static constexpr int kGameHeight = ibara::Machine::kScreenWidth;
  // The board's frame rate: MAME's set_refresh(HZ_TO_ATTOSECONDS(60.024)) (docs/notes/findings.md).
  static constexpr double kFrameRate = 60.024;

 private:
  enum class Mode { kMessage, kMenu, kGame };

  int run_loop();  // run()'s start and loop, inside the log run() keeps (run_log.h)
  // The window, its renderer, the game's texture, the type and sound. Returns why it could not, or an empty string.
  std::string init_sdl();
  // The first screen (app_start.cpp): every --rom remembered for its game; the game --play names (or --game's set)
  // at its title menu; with no game named, the game select. Returns false when the set of the game named cannot be
  // played (its message is on screen).
  bool open_named_game();
  // A set given at start for a game this release plays that is not right, and what is wrong with it. It is not
  // remembered; its game's card says so until that game gets a good one.
  struct RefusedSet {
    std::filesystem::path path;
    std::vector<RomProblem> problems;
    std::string inner;  // the zip inside it that was read as the set, or ""
  };
  using RefusedSets = std::map<std::string, RefusedSet>;  // by game id
  RefusedSets refused_sets_;
  bool open_first_screen(RefusedSets &refused);
  // The game select, the game played last behind it if its set is remembered, the card of `card` selected (null:
  // the game played last). With no set known for any game, the screen that says how to supply one.
  void open_game_select(const GameDesc *card);
  // Reads and checks the set at `path`, shown while it is (a second or two for the zip), each file marked as it is
  // read; a good set, or the game's own gone bad, is kept for the ROM check's table (set_marks_).
  RomSetResult read_shown(const std::filesystem::path &path, const GameDesc *want);
  // How each game's set stands as far as this run knows, in games()' order, for the screens before a ROM set.
  std::vector<RomMark> game_marks() const;
  std::map<std::string, RomMark> set_marks_;  // by game id: the sets read in this run
  std::map<std::string, std::string> set_inner_;  // by game id: the zip inside its set that was read, for the set in use
  // Every ROM set forgotten: the screen that says how to supply one.
  void show_no_set();
  // Reads and checks the set; on success starts the game (and remembers where its set is), otherwise shows what is
  // wrong (and prints it on stderr). Returns true if the game started. `want`: the game the set was named for (it is
  // checked as that game's set, and another game's is refused, named as such).
  bool open_rom_set(const std::filesystem::path &path, const GameDesc *want = nullptr);
  // A good set read: the game it is from runs from it (the one running stops first, its scores saved), its art is
  // made or taken from the cache, and settings.toml remembers where the set is. `menu`: open the game's menu (or the
  // first-start guide); else the menus stay where they are.
  void start_game(RomSetResult r, const std::string &shown, bool menu);
  // The game stops (its credit kept as a replay, its scores saved) and the program holds no game.
  void stop_game();
  // The path as shown: absolute, with the system's separators.
  static std::string shown_path(const std::filesystem::path &path);
  void start_machine(ibara::Roms roms);
  void restart_machine();  // power the board off and on again, from the saved EEPROM
  void show_message(std::function<Message()> make);
  bool pump_events();  // true when there was an event
  void menu_event(const SDL_Event &e);
  void poll_pad_directions();
  int frames_due();
  void run_frame(bool live);
  void update_picture();
  void render();   // into the canvas, which stays the render target
  void present();  // the canvas onto the window, and the screenshot's note over it
  bool ensure_canvas();
  // The window as settings_.window, settings_.screen and settings_.vsync say: a new choice of screen moves it there
  // (and asks to keep it), a new window mode is asked for on the screen it is kept to. `why` is said in the log.
  void apply_window(const char *why = "mode");
  // Asks for the window in settings_.window on the screen `on` (0: where the system puts it). Under --selftest the
  // ask is only recorded (window_asks_): its window stays hidden and never moves.
  void put_window(SDL_DisplayID on, const char *why);
  void place_window(const WindowAsk &a);  // the real window, as asked
  // The screens (displays.h): where they are read from, read again (true when the list changed).
  bool refresh_screens();
  // A screen came, went, or changed its size or scale: the window kept on one that is left (paused in play), or put
  // again on its own at its new size.
  void screens_changed();
  // The screen the window is on now: the one it was last put on, else the one the system has it on.
  SDL_DisplayID window_display() const;
  int screen_index(SDL_DisplayID id) const;  // in screens_, or -1
  std::string screen_shown(SDL_DisplayID id) const;  // as the menus name it ("2: LG ULTRAGEAR, 2560 x 1440")
  // The question after a move: kept, or the screen before put back (`timed_out`: no answer in time).
  void keep_screen(bool keep, bool timed_out = false);
  const ScreenList *screen_list_ = nullptr;
  std::vector<ScreenInfo> screens_;  // numbered, as last read
  SDL_DisplayID screen_on_ = 0;      // the screen the window is kept to (0: where the system puts it)
  SDL_DisplayID asked_on_ = 0;       // the screen it was last asked onto (0: none yet)
  ScreenChoice screen_applied_;      // the choice the window was last put for
  bool screen_started_ = false;      // the start's own placing is done: a later choice asks to be kept
  SDL_Point window_size_{};          // a window's size, as last asked
  bool screens_dirty_ = false;       // a screen event came: looked at once the events are read
  // The screen the window was on before this loop's events were read: once a screen is gone, the system names the
  // nearest one left for a window that was on it, so the one it was on is only known from before.
  SDL_DisplayID shown_on_ = 0;
  SDL_DisplayID screen_resized_ = 0;  // the screen whose size or scale changed (0: none)
  struct KeepScreen {
    bool on = false;
    float until = 0;            // menu time it goes back at
    ScreenChoice before;        // the choice before the move
    SDL_DisplayID before_on = 0;  // and the screen the window was on
    bool before_kept = false;   // whether that screen was the one it was kept to (else where the system put it)
  } keep_;
  // Every ask for the window, in order (the self-test reads them; the log says each).
  std::vector<WindowAsk> window_asks_;
  // The Display page's preview: the screen as the game would show it now, made at the canvas's size and halved.
  void make_screen_preview();
  // A screenshot of the game: the board's picture upright at its own 240 x 320, and the screen as shown, into
  // <data>/<game>/screenshots/. Called after render(), so the canvas holds the screen as shown.
  void take_screenshot();
  bool screenshot_key(const SDL_Event &e) const;  // `e` presses the screenshot key or pad button
  void save_eeprom_now();
  std::optional<Eeprom> startup_eeprom();
  void shutdown_game();
  bool handle_actions();  // true when there was one (or a setting changed)
  void apply_settings(bool first);
  void apply_game_sound();  // the amplifier for the game running, and the player's volume for it
  void save_settings_now();
  void pause();
  bool collect_art();  // true when the art arrived
  UiState ui_state() const;
  float ui_now() const;
  std::string game_id() const { return game_ ? game_->id : default_game().id; }

  // The self-test (app_selftest.cpp).
  struct SelfTest;
  void selftest_begin();
  void add_display_steps();  // the display settings and the screenshot, during play
  // The Controls page from the pause menu, a rebinding and rapid fire in play, a pad plugged in and pulled out;
  // ends on the pause menu.
  void add_controls_steps();
  void add_free_play_steps();  // the second start: free play turned on, a credit begun with Start alone
  // Save states from the pause menu (the slots, a state saved and loaded back exactly); starts and ends on the pause
  // menu.
  void add_states_steps();
  // The second start: the Replays page, the first start's credit played back exactly with fast-forward; starts and
  // ends on the title menu.
  void add_replay_steps();
  // The second start, in its free-play credit: the credit plain, then slow motion and frame advance.
  void add_speed_steps();
  // The third start, from the title menu: the idle loop, the language files, the update offer, the game data panel
  // (the check, a bad set, MAME's scores out and in); ends on the title menu.
  void add_launcher_steps();
  // The starts after those (selftest_packaging.cpp): --play and --rom as the launcher gives them, no game named, and
  // the program started from the unpacked release zip.
  void add_packaging_steps();
  // Ibara Kuro Black Label's starts (selftest_blk.cpp): its card, its title menu, a credit, a state and a replay,
  // its files in its own folder, and Ibara's set offered to its card.
  void add_blk_steps();
  // Pink Sweets' starts (selftest_pink.cpp): its card and the three cards together, its title menu in its own
  // colours, a credit, a state and a replay, its files in its own folder, and another game's set offered to its card.
  void add_pink_steps();
  // The gadgets (gadgets_selftest.cpp): the Gadgets page, the gadgets in play full and compact and off on a turned
  // screen, the speed meter against the machine's own count, the pace by the clock, and CPU timing in replays.
  void add_gadget_steps();
  // The sound's level (loudness_selftest.cpp): a credit's sound measured where it leaves for the device, the menus'
  // sounds against it, and the game's own volume.
  void add_loudness_steps();
  // The game select's starts (selftest_select.cpp).
  void add_select_steps();
  // Before a ROM set (selftest_before_rom.cpp): the board screens measured, a set chosen on the no-set screen and the
  // guide's page for it, that screen again once it is forgotten; and player 1's pad Start held in play.
  void add_before_rom_steps();
  void add_hold_start_steps();
  void add_zip_steps();  // zip-in-zip (selftest_zip.cpp)
  void add_screen_steps();  // the screen picker's starts (selftest_screens.cpp)
  void add_log_steps();  // a start of the log's self-test: its first picture, then out (log_selftest.cpp)
  bool before_rom_look(std::string &note);
  // What is wrong with a picture of the message screen `m`, read back dot by dot; empty: nothing.
  std::string board_problems(const std::vector<uint8_t> &rgb, int w, int h, const Message &m, bool waiting);
  // rom-check-rows: measures a picture of the message screen `m` for two lines of text closer than a whole row of its
  // grid (from one's lowest lit pixel to the next one's highest) and adds it to the log's count. Returns what is wrong;
  // `lines`: how many lines of text it found.
  std::string count_rows(const std::string &what, const std::vector<uint8_t> &rgb, int w, int h, const Message &m,
                         bool waiting, int *lines = nullptr);
  // rom-check-rows: the screen with the most to say where it has too little room, in both languages: fewer lines,
  // never closer, and a line saying how many are not shown, as many as it has fewer than with room.
  bool rows_left_out(std::string &note);
  // rom-check-rows: a pad's note (a long name) over the damaged-set screen, in both languages: whole, in the head's row,
  // no line closer than a row to it.
  bool rows_with_note(std::string &note);
  std::vector<uint8_t> target_pixels();       // the render target, as RGB
  std::vector<std::string> guide_header();    // the words along the top of the guide's page, left to right
  // What leaves the program for the device while what `put` queues plays, start to end. `least_gain`: the most the
  // limiter turned it down, as a gain.
  std::vector<float> sound_out(const std::function<void()> &put, double *least_gain = nullptr);
  void gadget_tick();                        // once a loop, in the gadgets' start
  void gadget_after_frame(uint64_t frame);  // after each board frame there
  // The play gadgets (gadgets_play_selftest.cpp): rank, medal, items and bombs against the game itself over a credit.
  void add_play_gadget_steps();
  void play_gadget_tick();
  void play_gadget_after_frame(uint64_t frame);
  // The boss and score pace gadgets (gadgets_versus_selftest.cpp), against the game's own memory frame by frame.
  void add_versus_steps();
  void versus_inputs();       // before each board frame: the presses, by the frame
  void versus_after_frame();  // after each board frame
  // Each game's own gadgets (games_gadgets_selftest.cpp), the same way.
  void add_games_gadget_steps();
  void games_gadget_inputs();
  void games_gadget_after_frame();
  // The drop order's panel against every item that comes into the air (drop_selftest.cpp), the same way.
  void add_drop_steps();
  void drop_inputs();
  void drop_tick();
  void drop_after_frame();
  // Their achievements (games_ach_selftest.cpp), the same way.
  void add_games_ach_steps();
  void games_ach_inputs();
  void games_ach_after_frame();
  // Under --selftest the board runs one frame a loop; for pace-by-clock it keeps the board's rate as for a player.
  bool real_timing_ = false;
  void selftest_tick();  // once a loop, before the frame
  void selftest_after_frame(uint64_t frame);
  void selftest_keep_replay(const Replay &r);  // a credit's replay, also in the self-test's OUT
  void selftest_finish();
  int selftest_bad_set_exit();
  bool shoot(const std::string &file, std::string &note);  // renders, reads the canvas back, writes OUT/file
  // type-game-glyphs: every alphabet of the game set by GameType on the canvas, each glyph checked against the
  // pixels it was cut from; writes OUT/file. Returns whether every check held.
  bool type_specimen(const std::string &file, std::string &note);
  // type-descenders: a line in the large face at the title menu's size and leading, with its p, q, g, y and j set
  // below the line, beside the same line as the game keeps them; every glyph pixel checked where it was set, and the
  // tails checked clear of the band's edge and of the next row. Writes OUT/file.
  bool type_descenders(const std::string &file, std::string &note);
  // type-title-menu: the title menu in English and in Japanese side by side; writes OUT/file.
  bool title_both_languages(const std::string &file, std::string &note);
  // copy-fits: every page, dialog, message screen and first-run step drawn in English and in Japanese, with each of
  // its entries selected in turn; every line of text drawn is measured (its ink) for running off the screen, out of
  // its clip or its panel, and into another line. Writes OUT/copy-fits/*.png (English beside Japanese) and a contact
  // sheet OUT/file. Leaves the menus on the game select. `dir`: the folder under OUT for the pictures; `only`: the
  // pages drawn (by their pictures' names), else every one.
  bool copy_fits(const std::string &file, std::string &note, const std::string &dir = "copy-fits",
                 const std::vector<std::string> &only = {});
  // The upright screen's starts (selftest_tall.cpp): every page and the game with the gadgets on a screen taller than
  // wide, at 1080 x 1920 and the main pages at other sizes; a resize across the square.
  void add_tall_steps();
  // Reads the canvas back. Returns false on failure.
  bool read_canvas(std::vector<uint8_t> &rgb, int &w, int &h);
  // How far the canvas `rgb` (`w` wide) differs, in the rectangle `where`, from the board's picture turned `rot`
  // degrees (mean difference of averaged blocks, 0-255).
  float picture_error(const std::vector<uint8_t> &rgb, int w, const SDL_FRect &where, int rot) const;
  // The display steps: renders the game as the settings say and reads it back.
  bool game_picture(std::vector<uint8_t> &rgb, int &w, int &h);
  static bool write_png(const std::filesystem::path &path, const std::vector<uint8_t> &rgb, int w, int h);

  Options opt_;
  bool selftest_mode() const { return opt_.selftest.has_value(); }

  SDL_Window *window_ = nullptr;
  SDL_Renderer *renderer_ = nullptr;
  SDL_Texture *canvas_ = nullptr;
  int canvas_w_ = 0, canvas_h_ = 0;
  SDL_Point test_canvas_{1920, 1080};  // the display the self-test pictures (its upright start changes it)
  SDL_Texture *game_tex_ = nullptr;  // 240 x 320, the upright picture
  GameScreen screen_;                // the picture as the display settings show it
  ScreenLayout layout_;              // where render() put it last
  SDL_FRect game_rect_{};  // where the picture goes on the canvas (before it is turned for the rotation setting)
  SDL_Texture *preview_ = nullptr, *preview_half_ = nullptr;  // the Display page's preview, full size and halved
  std::vector<uint32_t> upright_;
  bool game_drawn_ = false;

  // Screenshots: asked for by the key, taken after the next render; a note on screen says where it went.
  bool shot_wanted_ = false;
  // A note shown for a moment over the window (present()): a screenshot taken, a pad come or gone.
  std::string note_;
  uint64_t note_ns_ = 0;
  void show_note(const std::string &text);
  // A pad plugged in or pulled out: the input takes it, a note says whose it is, and play pauses for a player's
  // pad pulled out.
  void pad_event(const SDL_Event &e);
  // Fast-forward held in play: the board runs kFastForward times as fast, silent.
  bool fast_ = false;
  static constexpr int kFastForward = 3;
  // Slow motion (toggled): the board at half its rate, its sound an octave down. Frame advance: the board stopped,
  // `steps_` frames asked for by presses since. Either makes the credit casual.
  bool slow_ = false, stepping_ = false, slow_phase_ = false;
  int steps_ = 0;
  void play_speed_key(Sys s);

  // Replays: this credit's recording from power-on; a replay playing instead (its file, its head, its inputs).
  Replay rec_;
  std::optional<ReplayPlayer> player_;
  Replay playing_;
  std::filesystem::path playing_file_;
  bool replay_done_ = false, replay_exact_ = false;
  bool eeprom_from_state_ = false;  // a state was loaded since power-on: its EEPROM is not written to saves/
  std::vector<ReplayEntry> replays_;
  SDL_Texture *replay_tex_ = nullptr;
  int replay_tex_for_ = -1;  // the replay the texture shows
  std::filesystem::path last_replay_;  // the replay written last
  // Keeps the credit that ends as a replay, if it was one (a coin or Start was pressed).
  void finish_credit();
  void refresh_replays();
  void update_replay_picture();
  // Plays the replay from power-on on a board of its own. Returns false (with a note) when it cannot be read.
  bool watch_replay(const std::filesystem::path &file);
  void end_replay();   // played to its last frame
  void stop_replay();  // back to a board of the player's own, and the list

  // Save states: the slots' heads and pictures, and the state being written.
  std::array<StateHead, kStateSlots> slot_heads_{};
  std::array<SDL_Texture *, kStateSlots> slot_tex_{};
  std::future<std::string> save_job_;
  int save_job_slot_ = -1;
  void refresh_slots();
  void set_slot_picture(int slot);
  void save_state(int slot);
  bool load_state(int slot);
  void collect_save_job(bool wait);
  // A 240 x 320 texture holding `upright` (made, or reused).
  SDL_Texture *picture_texture(SDL_Texture *&tex, const std::vector<uint32_t> &upright);
  // The PNGs are made and written on worker threads, so play does not wait for them; the note follows.
  struct ShotDone {
    bool ok = false;
    std::string base;
    std::filesystem::path dir, native, shown;
  };
  std::deque<std::future<ShotDone>> shot_jobs_;
  std::set<std::string> shot_names_;  // the names taken this run, written or still being written
  void collect_screenshots();

  Settings settings_;
  Text text_;
  Audio audio_;
  Input input_;
  ArtJob art_job_;
  ArtTextures art_;
  std::unique_ptr<Ui> ui_;

  const GameDesc *game_ = nullptr;
  std::string set_shown_;  // the set's path as shown
  std::unique_ptr<ibara::Machine> machine_;
  std::vector<int16_t> sound_;
  std::optional<Eeprom> saved_eeprom_;  // what <game>/saves/eeprom.nv holds, as far as this run knows
  uint64_t frames_since_save_check_ = 0;

  HudText hud_;  // what the play screen's texts said when the game was paused
  // The gadgets beside the playfield (gadgets.h): fed after every board frame, drawn over the screen in play.
  Gadgets gadgets_;
  // Achievements and leaderboards (achievements.h): fed after every board frame; a plain credit's count.
  Achievements ach_;
  // Started by the launcher for one game and another game's title menu reached: the player is told, once a run, that
  // achievements count only for the session's game (Ui::session_note). True when it was said now.
  bool session_told_ = false;
  bool tell_session();
  // The launcher's session and its notes (ach_session_selftest.cpp).
  void add_session_steps();
  void session_inputs();  // before each board frame
  // The achievements' self-test (ach_selftest.cpp).
  void add_ach_steps();
  void ach_tick();    // each loop
  void ach_inputs();  // before each board frame: the presses, by the frame
  // The CPU timing a board powered on now takes (Settings, Game).
  ibara::Machine::CpuTiming wanted_timing() const {
    return settings_.cpu_cache_timing ? ibara::Machine::CpuTiming::cache : ibara::Machine::CpuTiming::interpreter;
  }
  // The CPU engine a board made now takes (settings.toml, cpu_engine): the recompiler where the system gives it
  // executable memory, else the interpreter, silently. About says which (engine_use_).
  void apply_cpu_engine();
  CpuEngineUse engine_use_ = CpuEngineUse::kNone;
  // The engine-fallback step's starts (engine_selftest.cpp).
  void add_engine_steps();

  Mode mode_ = Mode::kMessage;
  Message message_;
  std::function<Message()> message_make_;  // rebuilds the message (in another language)
  bool message_fit_ = false;               // the last message drawn fitted whole (draw_message)
  bool quit_ = false;
  // The log (run_log.h): the start's first picture said; how run() ended (-1: on an error, which it said).
  bool picture_logged_ = false;
  int exit_code_ = -1;
  bool fullscreen_ = false;             // the window is full screen now
  WindowMode last_full_ = WindowMode::kBorderless;  // the full-screen kind F11 returns to from a window
  int vsync_ = -1;                      // as last set on the renderer
  int window_applied_ = -1;             // the WindowMode last given to the window

  // Menu time, and held pad directions repeating.
  uint64_t start_ns_ = 0, ui_frames_ = 0;
  int held_dir_ = -1;
  float held_next_ = 0;
  bool dir_latched_ = false;  // a pad direction still held from binding it moves nothing until let go
  int test_frames_ = 0;  // frames left of the test switch held for the operator menu
  struct Restart {
    bool on = false;
    uint64_t coin_at = 0, start_at = 0, show_at = 0;
  } restart_;

  // Pacing: emulated frames follow a clock at the board's rate, nudged by at most half a percent to keep the
  // queued sound near its target, so sound and picture stay in step without a change of pitch.
  uint64_t last_tick_ns_ = 0;
  double frame_credit_ = 0;
  double queued_avg_ = 0;
  double queue_target_ = 800;  // samples at 16,000 Hz: the latency setting

  std::unique_ptr<SelfTest> st_;

  // --- The launcher's side (app_launcher.cpp) ---

  // Pickers: the system's file or folder dialog, open while the menus go on; its answer arrives on another thread and
  // is collected once a loop. Under --selftest no dialog opens: the answer is the one the self-test planted.
  enum class PickFor { kRomZip, kRomFolder, kScoresFile, kScoresFolder, kExport };
  struct Pick;
  std::shared_ptr<Pick> pick_;
  PickFor pick_for_ = PickFor::kRomZip;
  int pick_game_ = -1;  // the game the answer is for (games()), or -1 from the screen before the menus
  void pick(PickFor what, int game);
  bool collect_pick();  // true when an answer was dealt with

  // The game data panel: the facts shown for one game, a check of its set under way, a set picked being read, MAME's
  // scores read and waiting for the player's yes.
  struct GameData {
    int game = -1;
    std::string size, scores;
    bool checked = false, check_ok = false;
    std::string verdict, message;
    std::string inner;  // the zip inside the set checked that was read as the set, or ""
    bool message_bad = false;
    std::vector<std::pair<std::string, std::string>> files;
  } gd_;
  std::future<RomSetResult> check_job_;
  bool check_new_ = false;  // the job reads a set picked (to use it if it is good), not the one in use
  std::filesystem::path check_path_;
  std::optional<Eeprom> import_;
  std::filesystem::path import_from_, import_backup_;
  void refresh_game_data(int game);
  GameDataView game_data_view() const;
  void check_rom_set(int game, const std::filesystem::path &path, bool new_set);
  bool collect_check();
  // What a check of `g`'s set found, on the panel: each of the game's files, then what concerns the set as a whole.
  void show_check(const GameDesc &g, const std::vector<RomProblem> &problems);
  void show_refused_set(int game);  // the panel opens on what is wrong with the set given at start, if one was refused
  void forget_rom_set(int game);
  // MAME's nvram: the file picked, or the eeprom file inside the folder picked; read and checked (512 bytes, the
  // form both keep), then put in place at once or after the player says yes.
  void read_mame_scores(int game, const std::filesystem::path &picked);
  void import_scores(int game);
  void export_scores(int game, const std::filesystem::path &to);
  void open_game_folder(int game);
  void game_data_action(Action a);
  // A card chosen whose game has a set remembered but is not running (app_games.cpp): its set is checked again on
  // the game data panel and, when it checks out, that game starts at its title menu (`switching_`: its index).
  void switch_game(int game);
  bool finish_switch(int game, bool ok);  // after the check: true when the game started and its menu opened
  int switching_ = -1;
  // The cards of the games not running, from their kept art.
  mutable CardArt cards_;

  // Updates: the check at start and the one asked for; the newer release waiting to be offered, and offered.
  UpdateCheck update_;
  bool update_manual_ = false;
  std::optional<Release> offer_, offered_;
  bool launcher_ = false;  // started by the launcher (RECOMPLAUNCHER_DATA set): it updates the program
  // GitHub's answer, from the request or planted by the self-test. `manual`: asked for now (the outcome is said
  // either way; a skipped version is offered again).
  void update_answer(const std::optional<std::string> &json, bool manual);
  bool collect_update();
  void offer_update_if_calm();

  // Idle: in the menus the program draws only while something moves, and otherwise waits for input.
  uint64_t redraw_until_ns_ = 0;
  uint64_t draws_ = 0;          // pictures drawn (render() calls), for the self-test's count
  bool legacy_loop_ = false;    // the loop as it was before (for measuring the difference): draws every loop
  void poke();                  // something changed: draw for the next moment
  bool wants_draw(int ran);
  void wait_idle();
  bool idle_waits() const;      // the loop may wait (not under --selftest, but for its idle steps)
  uint64_t boot_hold_frame() const;  // behind the menus the board runs to here, then waits for Play
};

}  // namespace rg
