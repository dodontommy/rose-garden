// RoseGarden.exe: the window, the loop, the menus and the machine in them (docs/spec/app.md).
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <atomic>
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
#include "board.h"
#include "bullet_view.h"
#include "card_art.h"
#include "clip.h"
#include "clip_shadow.h"
#include "data_dir.h"
#include "displays.h"
#include "draw.h"
#include "gadget_screen.h"
#include "gadgets.h"
#include "games.h"
#include "ghost.h"
#include "ghost_view.h"
#include "hud.h"
#include "input.h"
#include "loop_cost.h"
#include "machine.h"
#include "museum.h"
#include "museum_view.h"
#include "pacing.h"
#include "play_canvas.h"
#include "rank_story.h"
#include "rank_view.h"
#include "replay.h"
#include "replay_marks.h"
#include "romset.h"
#include "run_ahead.h"
#include "screen.h"
#include "screens.h"
#include "settings.h"
#include "states.h"
#include "text.h"
#include "ui.h"
#include "update.h"

namespace rg {

struct SelftestLog;  // what the self-test's starts share (selftest_groups.h)
struct PracticeState;  // practice_state.h
class ReplaySeek;      // replay_seek.h: included where it is used (app.cpp, app_replay_bar.cpp)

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

  // A self-test group's own steps (selftest_groups.h): each group's file defines it for a tag of its own, and sees all
  // the App holds there.
  template <typename Group>
  void group_steps();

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
  // Play at the board's rate (pacing.h): the clock the loop goes by (the system's; the self-test's made-up one while
  // it measures the loop, with its own vertical sync), the pacer, and whether this loop is paced (in play, not
  // fast-forwarded, slowed or stepping).
  SystemClock system_clock_;
  PaceClock *clock_ = &system_clock_;
  bool clock_vsync_ = true;  // the made-up clock's vertical sync
  Pacer pacer_;
  bool paced_ = false;
  uint64_t loop_board_ns_ = 0;  // the time the loop's board frames took (the run-ahead not counted)
  bool pacing_wanted() const;
  bool vsync_on() const { return clock_ == &system_clock_ ? settings_.vsync : clock_vsync_; }
  // The board's frames a second: its own rate, nudged by at most half a percent to keep the sound's queue at its
  // target (and the queue dropped after a stall).
  double board_rate();
  // Run-ahead (Settings > Game; runner/run_ahead.h): the frames run ahead in this loop (0: none), and whether the
  // last picture is the run-ahead's.
  ibara::RunAhead ahead_;
  int ahead_now_ = 0;
  bool ahead_shown_ = false, ahead_failed_ = false;
  // Each board frame's sound goes out once: the last frame whose sound has (a run-ahead's goes out before the real
  // frame's, which is then not heard), whether the frame just run was heard, and the first frame run ahead that was.
  uint64_t heard_until_ = 0;
  bool frame_heard_ = false;
  int ahead_heard_from_ = 0;
  // What this computer takes: a board frame, a run-ahead's quick save and load, and a frame run ahead (more than a
  // real one: the recompiler makes again what it made from code the board went back over), all as measured lately;
  // and the board frames measured.
  double frame_ns_avg_ = 0, quick_ns_avg_ = 0, ahead_frame_ns_avg_ = 0;
  uint64_t frames_measured_ = 0;
  // The most frames run-ahead runs here at full speed (2 until enough is measured); and those it runs now.
  int run_ahead_most() const;
  int run_ahead_wanted() const;
  void run_ahead_now();  // after the loop's frames
  // The input-delay group's (input_delay_selftest.cpp): before each board frame, after it, and once a loop.
  void add_input_delay_steps();
  void input_delay_inputs();
  void input_delay_after_frame();
  void input_delay_tick();
  void input_delay_present();  // in the present: work of its own, for a present slow by its work (input-delay-learnt)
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
  // again on its own at its new size. True when anything shown changed (the list, the window, a note).
  bool screens_changed();
  // The screen the window is on now: the one it was last put on, else the one the system has it on.
  SDL_DisplayID window_display() const;
  int screen_index(SDL_DisplayID id) const;  // in screens_, or -1
  std::string screen_shown(SDL_DisplayID id) const;  // as the menus name it ("2: LG ULTRAGEAR, 2560 x 1440")
  // The question after a move: kept, or the screen before put back (`timed_out`: no answer in time).
  void keep_screen(bool keep, bool timed_out = false);
  // The game settled (kept, or moved with no question) on the gadgets' own screen: that means With the game.
  void gadgets_follow_game(int game_screen_index);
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

  // The gadgets' own screen (gadget_screen.h, app_gadget_screen.cpp).
  GadgetWindow gadget_window_;              // the second window, on a real screen (never under --selftest's made-up ones)
  std::shared_ptr<const ArtSet> art_set_;   // the art cut for the game running, for that window's own renderer
  SDL_DisplayID gadget_on_ = 0;             // the screen the dashboard is on now (0: the gadgets are beside the game)
  SDL_DisplayID gadget_failed_ = 0;         // a screen its window could not be made on (not tried again)
  std::string gadget_key_;                  // what it showed when last drawn
  uint64_t gadget_frame_ = 0;               // and the board frame it showed then
  bool gadget_dirty_ = true;                // something it shows changed outside the gadgets (a setting, the art)
  uint64_t gadget_draws_ = 0;               // dashboards drawn (the self-test counts them)
  uint64_t gadget_draw_ns_ = 0;             // the time the last one took, drawn and handed to its window
  uint64_t gadget_draw_cpu_ns_ = 0;         // and the loop's thread's time on the processor in it (thread_cpu_ns)
  // Under --selftest (made-up screens): the dashboard drawn on the main renderer at the screen's size; and the Gadgets
  // page's picture of it, halved.
  SDL_Texture *gadget_tex_ = nullptr;
  SDL_Texture *gadget_preview_ = nullptr;
  bool gadget_measure_ = false;  // the self-test's measure: drawn into a real window, kept hidden
  // The screen the dashboard belongs on now, or 0: With the game, before a ROM set, its screen not connected, or the
  // game's own screen.
  SDL_DisplayID gadget_target() const;
  // Once a loop, after the game's screen is shown: the window opened, moved or closed as the choice and the screens
  // say, and drawn when what it shows changed (at most once a board frame).
  void update_gadget_screen();
  // What it shows now, and the dashboard drawn on the current target of `r` at `w` x `h`.
  DashScene gadget_scene() const;
  void draw_gadget_screen(SDL_Renderer *r, Text &text, ArtTextures &art, int w, int h);
  // The size of the gadgets' screen in pixels (0 x 0 with none).
  SDL_Point gadget_screen_size() const;
  // The self-test's own (selftest_gadget_screen.cpp).
  void add_gadget_screen_steps();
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

  // The self-test (app_selftest.cpp, selftest_first_starts.cpp and the files they name).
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
  // The clip button (clip_button_selftest.cpp): a credit with presses by the frame, clips in play, paused and in its
  // replay, the board's frames against a board with no clip.
  void add_clip_button_steps();
  void clip_inputs();       // before each board frame
  void clip_after_frame();  // after each board frame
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
  PlayCanvas play_canvas_;           // the screen in play, drawn again only where it changed (play_canvas.h)
  // The self-test's (light-frame): play drawn the plain way, all of it each frame; the clock the gadgets read.
  bool plain_play_ = false;
  uint64_t test_now_ = 0;
  ScreenLayout layout_;              // where render() put it last
  SDL_FRect game_rect_{};  // where the picture goes on the canvas (before it is turned for the rotation setting)
  SDL_Texture *preview_ = nullptr, *preview_half_ = nullptr;  // the Display page's preview, full size and halved
  std::vector<uint32_t> upright_;
  bool game_tex_current_ = false;  // game_tex_ holds upright_ (update_picture sends a changed picture only)
  bool game_drawn_ = false;
  // Settings > Display, Enemy bullets (bullet_view.h): the marks over the picture shown. upright_ stays the board's own
  // picture (the native screenshot, the states' and replays' pictures); with marks, game_tex_ gets upright_marked_,
  // made from marked_board_ (the board's picture with the marks).
  BulletView bullets_;
  std::vector<uint32_t> marked_board_, upright_marked_;
  bool bullet_marks_on() const { return settings_.enemy_bullets != EnemyBullets::kOff && bullets_.offered(); }
  bool picture_marked_ = false;  // the picture shown now has marks
  // The picture beside the Enemy bullets row: the game's own (taken in play now and then, or under the pause menu,
  // and kept in the game's cache), else the program's sample; the look shown in still_tex_.
  BulletStill still_;
  uint64_t still_next_frame_ = 0;  // the next frame play may take a still at
  bool still_unsaved_ = false;     // taken in play, not yet written to the cache
  bool still_looked_ahead_ = false;  // under this pause menu, the bullets two frames on were looked for
  // Those bullets and their picture, for the board's frame paused on (paused_ahead_frame_): with the marks off in play
  // the finder knows none, so the marks turned on under the pause menu are drawn on that picture (update_picture).
  std::vector<uint32_t> paused_ahead_picture_;
  std::vector<BulletMark> paused_ahead_marks_;
  uint64_t paused_ahead_frame_ = ~uint64_t{0};
  bool draw_paused_ahead();
  SDL_Texture *still_tex_ = nullptr;
  int still_tex_look_ = -1;
  const BulletStill *still_tex_of_ = nullptr;
  uint64_t still_serial_ = 0, still_tex_serial_ = ~uint64_t{0};  // stills taken; the one in still_tex_
  BulletStill sample_still_;
  void take_still(const std::vector<uint32_t> &board, const std::vector<BulletMark> &marks, bool save);
  void save_still();
  void update_still_texture();  // for the Display page: the still and the look chosen, into still_tex_

  // Screenshots: asked for by the key, taken after the next render; a note on screen says where it went.
  bool shot_wanted_ = false;
  // A note shown for a moment over the window (present()): a screenshot taken, a pad come or gone, a clip. `seconds`:
  // how long it stays (a sentence saying why something failed stays longer); `clip`: it says a clip is being made, and
  // a thin line along its foot shows how far.
  std::string note_;
  uint64_t note_ns_ = 0;
  // Whether a mark over play (a replay, the speed, a casual credit) or a note shows now: on an upright screen the
  // gadgets then leave them a place (plan_gadgets' `marks`). `marks_held_`: the self-test's, as if one did.
  bool marks_shown() const;
  bool marks_held_ = false;
  float note_for_ = 2.8f;
  bool note_clip_ = false;
  SDL_FRect note_plate_{};  // where draw_note drew it last, on its target (the self-test measures it)
  void show_note(const std::string &text, float seconds = 2.8f, bool clip = false);
  // Draws the note, if one is showing, over the render target, `w` x `h` (present(): the window; the self-test's
  // pictures: the canvas).
  void draw_note(int w, int h);
  // A pad plugged in or pulled out: the input takes it, a note says whose it is, and play pauses for a player's
  // pad pulled out.
  void pad_event(const SDL_Event &e);
  // A suspend and resume (app_resume.cpp): each loop, the loop's clock and the wall's held against the last loop's; a
  // jump of either pauses play and lets the time away go (no frames owed for it, the sound queue from empty).
  void resume_watch();
  // The first start on a handheld's screen (1280 x 800 or smaller, or SteamDeck in the environment): full screen, the
  // picture fitted, the gadgets compact, the hints the pad's; the guide's welcome says so (app_resume.cpp).
  void suit_small_screen();
  void after_gap(const std::string &why);
  uint64_t watch_mono_ = 0;  // SDL_GetTicksNS at the last loop's look
  int64_t watch_wall_ = 0;   // SDL_GetCurrentTime then (ns since 1970)
  uint64_t gaps_seen_ = 0;   // suspends seen so far
  // A playback device gone or come (app_resume.cpp): play pauses when one goes; when the program's own went, the
  // sound opens again on the device that comes, its volumes as they were.
  void audio_event(const SDL_Event &e);
  bool audio_lost_ = false;  // the device the sound was on went away, and none has been opened since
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
  // `seek_to`: it runs on unseen to that frame first (seek_, a moment of the rank's story). `start`: it goes there (a
  // mark chosen on the replays page) through its seek (replay_seek_) once that can, the bar saying so meanwhile.
  bool watch_replay(const std::filesystem::path &file, uint64_t seek_to = 0, uint64_t start = 0);
  void end_replay();   // played to its last frame
  void stop_replay();  // back to a board of the player's own, and the list

  // Practice (app_practice.cpp; practice.h, practice_state.h): the page's jobs and the practice credit in play.
  std::unique_ptr<PracticeState> practice_;
  // A game's practice let go (another game, the game stopped) while a worker of it was still busy: kept until each is
  // done (practice_tick), so the menus never wait for a start that cannot be stopped; at the end, waited for unseen.
  std::vector<std::unique_ptr<PracticeState>> practice_retired_;
  void practice_retire();
  PracticeState &practice();  // made for the game running on first use
  void practice_open();       // the page opened: its pictures, ranks and the player's replays
  void practice_leave();      // left: its jobs stop
  // A start from a stage or boss, made on a worker; a challenge's on the board that is the same for everyone.
  void practice_start_now(const PracticeSetup &setup, const std::optional<Challenge> &challenge = std::nullopt);
  void practice_open_replay(int index);                 // a replay's moments, on the page
  void practice_take_over();                            // the moment chosen of the replay open
  void practice_take_over_here();                       // the replay playing, where it is
  void practice_cancel();                               // a start being made let go
  void practice_again();                                // Start again
  void practice_change();                               // Change the start: back to the page
  void practice_end();                                  // practice is over; its credit goes as any other
  bool practising() const;
  // The credit made goes into play: the board the player had goes (its credit kept).
  void begin_practice(std::unique_ptr<PracticeCredit> c, const std::string &what);
  bool practice_tick();          // once a loop: the jobs' results; true when something changed
  void practice_after_frame();   // after each board frame of a practice credit
  void practice_stop_jobs();     // the page's jobs stop (a start being made is waited for)
  PracticeView practice_view() const;
  void practice_save_choice();
  bool practice_replay_picture(int index);  // the page's picture of the replay listed at `index`
  // The self-test's copy-fits: the replay listed at `index` opened, its moments waited for (at most `seconds`) and the
  // first one's picture made, as the page shows them once found. Empty, or what did not come.
  std::string practice_moments_now(int index, double seconds);
  // The practice-screen groups (practice_screen_selftest.cpp).
  void add_practice_screen_steps();

  // Going about a replay (app_replay_bar.cpp): its seek (replay_seek.h), kept while the replays page stays open after
  // it so that watching it again finds every place at once; and the bar along the foot of the screen, there for a few
  // seconds after a key is touched: left and right go by five seconds (held, faster), the shoulder buttons (Page Up,
  // Page Down) from mark to mark, the mouse drags it. A place asked for is shown on the bar first, then gone to in the
  // next loop, or once the seek's worker has reached it.
  std::unique_ptr<ReplaySeek> replay_seek_;
  std::filesystem::path seek_file_;
  struct Bar {
    float shown_at = -10, until = -10;  // menu time it came, and the time it stays until (then it fades)
    bool has_target = false;  // a place asked for, not yet shown
    uint64_t target = 0;
    bool committed = false;   // let go of (a place held or dragged to is not gone to until then)
    bool shown_once = false;  // a picture with it on the bar has been drawn: the jump comes after
    bool key_left = false, key_right = false;
    int pad_held = 0;         // the pad's direction held, -1 left, +1 right
    float held_since = 0, next_repeat = 0, settle_at = 0;
    bool dragging = false, hover = false;
    float hover_x = 0;
    float hover_at = -1;  // when the pointer last moved over the bar (its tip or the label: the fresher is named)
    bool cursor = false;      // the bar showed the mouse's pointer, hidden in full screen in play
    std::string label;        // the mark gone to, or why a jump failed
    bool label_bad = false;
    float label_at = -10;
    uint64_t asked_from = 0;  // where the replay stood when the place asked for was first stepped to
    // What the jumps did, for the self-test: how many, the last one's frame and time.
    uint64_t jumps = 0, last_frame = 0;
    double last_seconds = 0;
  } bar_;
  void open_seek(const Replay &r, const std::filesystem::path &file);
  void close_seek();
  bool replay_bar_event(const SDL_Event &e);  // in play during a replay: true when the event was the bar's alone
  void replay_bar_tick();                     // once a loop, before the frames: held keys, the jump due
  void bar_show();
  void bar_go(uint64_t frame, bool commit);   // a place asked for (from where it stands or the place asked last)
  void bar_mark(int dir);                     // the next mark, or the one before
  std::string bar_no_mark(int dir) const;     // what the bar says when there is none that way (yet)
  bool seek_in_selftest() const;              // this self-test group watches replays with their seek (the bar's)
  bool seek_in_test_ = false;                 // so does this start's (the clip button's: a clip after a jump)
  bool bar_jump();                            // the jump asked for, when it can be made: true when the board moved
  float bar_alpha() const;
  uint64_t bar_base() const;                  // where a step goes from: the place asked for, else the frame shown
  std::vector<ReplayMark> seek_marks() const;
  ReplayBarView replay_bar_view() const;
  // A point on the window (as SDL's render coordinates give it) on the canvas, and back.
  SDL_FPoint canvas_point(float x, float y) const;
  SDL_FPoint window_point(float x, float y) const;
  // The replays page: the marks of the selected replay, from its moments file or its seek.
  std::vector<ReplayMark> sel_marks_;
  bool sel_marks_known_ = false;
  int sel_marks_for_ = -1;
  void update_replay_marks();
  // The replay-screen groups' (replay_screen_selftest.cpp): after each board frame, the frames shown held against the
  // straight playback.
  void replay_screen_after_frame(uint64_t frame);

  // Challenges (app_challenge.cpp; challenge.h): the game's challenges folder and the proofs kept of each; a file
  // opened (picked or dropped), refused in words or kept there and selected; one started, judged after each frame of
  // its credit, its end over the frozen game with the replay kept as proof; a proof checked again on a worker.
  std::filesystem::path challenges_dir() const;
  void challenge_list();  // the folder and the proofs read again
  // A file read: refused in words (false), or kept in the folder and selected on the page. Picked (from the Practice
  // page), the page says either. `dropped` on the window: the menus are left for the Practice page only for one kept,
  // and not while the first-start guide or the challenge maker is open (a toast says so then, or says why it was
  // refused; the page says why only if it is already open).
  bool challenge_open_file(const std::filesystem::path &file, bool dropped = false);
  void challenge_pick_file();  // Open a challenge file: the system's picker
  void challenge_select(const Challenge &c);  // the Practice page's Challenges tab, on it
  void challenge_start(int index);  // the one listed at `index`
  void challenge_begin(const Challenge &c);  // its credit in play, judged from now
  void challenge_decided();  // the judge has decided: the replay kept as proof, the end page
  void challenge_save();     // the one made (Ui::challenge_draft) written to the folder
  void challenge_check_proof(int index);  // of the one listed at `index`, or -1: the try just ended
  bool challenge_tick();     // once a loop: a proof's check collected
  bool challenge_held() const;  // a challenge's credit decided: no further frame runs under its end
  ChallengeView challenge_view() const;
  bool text_input_on_ = false;  // the system's text input started for the name or line being typed

  // Clips (app_clips.cpp): the clip button saves the last seconds of the credit or the replay shown (Settings > Game:
  // its length and size) as a video, made on a board of its own (clip.h) while play goes on. A press while one is being
  // made waits its turn, kClipsWaiting at most. In a replay a stretch between two marks is saved the same way.
  struct ClipAsk {
    const GameDesc *game = nullptr;
    std::shared_ptr<const ibara::Roms> roms;
    Replay replay;                                      // the credit from power-on, with its inputs
    uint64_t first = 0, last = 0;                       // the board frames it shows (ClipRequest)
    std::shared_ptr<const std::vector<uint8_t>> state;  // a state of the same credit before `first`, or null
    uint64_t max_bytes = 0;
  };
  // A clip made or not (the self-test reads them).
  struct ClipOutcome {
    std::string game;
    uint64_t first = 0, last = 0;
    bool from_state = false;
    bool ok = false;
    std::filesystem::path file;
    std::string error, detail;
    std::string note;  // what the note said when it ended
    double seconds = 0;
  };
  static constexpr size_t kClipsWaiting = 3;
  static constexpr size_t kClipStatesKept = 2;
  ClipJob clip_job_;
  bool clip_reported_ = true;           // the job's end is said (or no job was started)
  ClipOutcome clip_running_;            // what the job makes
  std::future<ClipRequest> clip_prep_;  // the next job's request, put together (its ROMs copied) on a worker thread
  std::deque<ClipAsk> clip_queue_;      // the presses waiting
  std::vector<ClipOutcome> clip_outcomes_;
  bool clip_background_ = true;         // the job's thread gives way to every other (ClipRequest::background)
  // The game's ROM set for clips, copied as the game is loaded (start_game).
  std::shared_ptr<const ibara::Roms> clip_roms_;
  const GameDesc *clip_roms_game_ = nullptr;
  // States of the credit or the replay shown, every clip_state_every_ frames (the last kClipStatesKept), made by a
  // board in the background (clip_shadow.h), never on the loop: a clip starts from the last one before its first frame
  // rather than from power-on. A board of another credit wants a new one, started after the first frame it runs
  // (`shadow_pending_`), from power-on or from the state loaded (`shadow_from_`).
  ClipShadow clip_shadow_;
  bool shadow_pending_ = false;
  bool shadow_lower_ = true;  // its thread below every normal one (the self-test says no)
  // Under the self-test, only the starts that test it run it (the clip button's, gadgets' pace, light-frame's): one more
  // board beside every start's would crowd the groups run side by side (docs/notes/findings.md).
  bool shadow_in_test_ = false;
  std::shared_ptr<const std::vector<uint8_t>> shadow_from_;
  uint64_t shadow_from_frame_ = 0;
  size_t shadow_poke_ = 0;  // the next of the shown recording's writes to work RAM to hand over
  uint64_t clip_state_every_ = 3600;
  // What handing frames to that board took the loop (the self-test reports it): the longest frame's, the longest at a
  // frame a state is kept at, all frames' and how many, and the longest start of it (once a credit).
  double clip_feed_ms_ = 0, clip_feed_state_ms_ = 0, clip_feed_total_ms_ = 0, shadow_start_ms_ = 0;
  uint64_t clip_feed_frames_ = 0;
  // A replay's marks: the frames of the stretch's start and end (-1: not set), and the state before its start.
  int64_t mark_in_ = -1, mark_out_ = -1;
  std::shared_ptr<const std::vector<uint8_t>> mark_state_;
  Replay playing_full_;  // the replay playing, with its inputs (playing_ keeps its head)
  std::filesystem::path media_opened_;  // the folder the pause menu's entry opened last
  // Quitting while clips are made or waiting: the program stays open until they are saved, a note saying so; quitting
  // again stops at once (they are lost). Under the self-test only where a step asks (clip_quit_test_).
  bool clip_quit_wait_ = false, clip_quit_test_ = false;
  size_t clips_to_go() const;  // the clip being made and those waiting
  bool clips_hold_quit();      // the quit asked for put off for the clips: true while it is
  // The plate's top in play, clear of the gadgets left of the game: below them, else above them, else as it was.
  float note_clear_of_gadgets(const SDL_FRect &plate, int w, int h, float u) const;
  void clip_button();       // the button pressed: in play, paused, in a replay
  void clip_mark();         // a replay's next mark: its start, its end, then the stretch saved
  void clip_clear_marks();
  // Takes the clip asked for, or queues it; says so. False when the queue is full.
  bool ask_clip(ClipAsk ask, const std::string &saying);
  void start_clip_prep();
  void collect_clips();     // once a loop: a request ready started, a job ended said, the next one begun
  void keep_clip_state();   // after each board frame: the frame handed to the board in the background
  void forget_clip_states();  // a board of another credit: its states are no use
  // The board moved to another frame or timeline (a practice start or Start again, a jump in a replay): the states
  // kept go and the board in the background starts again from the board as it is: `board_state`, a state of it now
  // (copied), or null: one taken now; only when that board runs at all. A replay's marks stay with `keep_marks` (a
  // jump in the same replay).
  void clip_states_from_board(const std::vector<uint8_t> *board_state, bool keep_marks);
  std::shared_ptr<const std::vector<uint8_t>> clip_state_before(uint64_t frame) const;
  void open_media_folder();

  // The replay board (app_board.cpp; board.h, board_view.h): made when the Shared runs page opens or a replay is shared,
  // never before. Each request is a job of its own; leaving a page lets its jobs go at once (they end on their own).
  std::unique_ptr<Board> board_;
  Board &board();
  BoardView board_view_;
  BoardJob board_list_job_, board_more_job_, board_run_job_, board_share_job_, board_remove_job_;
  int board_page_ = 0;           // the last page of the list asked for
  BoardRun board_run_;           // the run open (its replay read strictly)
  std::filesystem::path board_run_file_;  // its replay written for watching and racing (board/open/)
  std::unique_ptr<GhostJob> board_race_job_;  // its ghost being made, to race
  std::string board_race_name_;               // whose
  bool board_watching_ = false;  // the replay playing is the run open: its end and Stop go back to it
  std::filesystem::path board_share_file_;  // the replay being shared
  std::string board_share_name_;
  std::string board_remove_code_;       // the run being taken off the board
  std::vector<SharedRun> shared_runs_;  // this game's, as shared.json says
  std::map<std::filesystem::path, std::string> kept_runs_;  // the runs kept from the board on the replays page: the name
  void board_action(Action a);
  bool board_tick();            // once a loop: the answers come in
  void board_ask_list(bool more);
  void board_read_shared();     // shared_runs_ read again
  void board_paste();           // the clipboard's text into the name or code typed
  void board_copy(const std::string &code);
  void board_race_ready();      // the ghost made: chosen, and the game played
  // The replays page's row of a replay: its code if shared, the name of a run kept from the board, and why it would
  // not be ranked.
  void board_replay_view(const ReplayEntry &e, ReplayView &v) const;
  void forget_kept_run(const std::filesystem::path &replay);  // a run kept from the board deleted: its note too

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
  std::vector<int16_t> sound_, sound_twice_;  // a frame's sound; in slow motion, each sample twice
  std::optional<Eeprom> saved_eeprom_;  // what <game>/saves/eeprom.nv holds, as far as this run knows
  uint64_t frames_since_save_check_ = 0;

  HudText hud_;  // what the play screen's texts said when the game was paused
  // The gadgets beside the playfield (gadgets.h): fed after every board frame, drawn over the screen in play.
  Gadgets gadgets_;
  // The rank story (rank_story.h): what moved the rank, told by the game's own stores, attached to every board; kept
  // beside the credit's replay when it is the whole of the recording.
  RankStory story_;
  // Beside it, the credit's marks (rank_view.h): lives lost, bosses, game overs; kept beside the replay too.
  RankMarks marks_;
  // The rank's story's screen (app_rank.cpp, ui_rank.cpp): the story shown and where it comes from. `live`: the credit
  // just played (its replay is written when one of its moments is watched); else the replay `replay`. A replay kept
  // without its story beside it has it told on a worker thread (`job`), `progress` as it goes.
  struct RankScreen {
    std::shared_ptr<const std::vector<RankView>> views;
    RankStory story;
    RankMarks marks;
    bool live = false;
    std::filesystem::path replay;
    std::string when, problem;
    std::future<std::string> job;
    std::shared_ptr<std::atomic<float>> progress;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::shared_ptr<RankStory> told;
    std::shared_ptr<RankMarks> told_marks;
  } rank_;
  std::vector<std::future<std::string>> rank_dropped_;  // jobs let go (the page closed), finishing on their own
  // The quiet note over the game after a game over, which the rank's story's key opens (never by itself).
  bool rank_note_on() const;
  void open_rank_live();
  // `push`: over the page shown (the replays, the end of a replay, the Records page).
  void open_rank_of_replay(const std::filesystem::path &file, const std::string &when, bool push);
  void open_rank_of_best();
  bool collect_rank_job();  // true when it finished now
  void close_rank();
  void show_rank(std::shared_ptr<const std::vector<RankView>> views);
  // One of the three moments of the credit shown: its replay played from a few seconds before it.
  void rank_moment(int index);
  // A replay running on, unseen and unheard, to a frame (a moment watched), behind the restart page.
  struct Seek {
    bool on = false;
    uint64_t to = 0;
  } seek_;
  // The rank screen's starts (rank_screen_selftest.cpp).
  void add_rank_screen_steps();
  void rank_screen_inputs();
  void rank_screen_after_frame();
  // The ghost (ghost.h, ghost_view.h; app_ghost.cpp): Settings > Game's choice made a track, the follower that keeps it
  // in step with the board in play, the view that paints it over the picture, and the line said at each stage and boss.
  // A credit with a ghost is as plain as one without: they only read the board.
  std::shared_ptr<const GhostTrack> ghost_track_;
  std::string ghost_source_;   // the file the track was read from (empty: none)
  bool ghost_best_ = false;    // the track is the player's best run (else the file chosen)
  bool ghost_have_best_ = false;  // the game has a best run to race (Settings > Game says "none yet" else)
  bool ghost_best_unusable_ = false;     // its track could not be made (Settings > Game says so)
  std::filesystem::path ghost_best_failed_;  // the best run whose track could not be made: not tried again
  std::string ghost_best_problem_;           // and why
  GhostChoice ghost_applied_ = GhostChoice::kOff;  // the choice the track was made for
  GhostFollower ghost_follow_;
  GhostView ghost_view_;
  std::vector<uint32_t> ghost_picture_;  // the board's picture with the ghost painted over it, as shown
  int ghost_painted_ = 0;                // pixels the last picture's ghost took
  // Every plain credit's own track, made as it is played, kept beside its replay (the next best run is ready at once).
  GhostRecorder ghost_rec_;
  bool ghost_rec_whole_ = false;  // it has followed the board from power-on
  // A track made from a replay on a worker thread: the best run kept before tracks were (kBest), or a replay the
  // replays page saves as a ghost (kSave, then the save picker).
  enum class GhostWork { kNone, kBest, kSave };
  std::unique_ptr<GhostJob> ghost_job_;
  GhostWork ghost_work_ = GhostWork::kNone;
  std::filesystem::path ghost_job_replay_;
  std::filesystem::path ghost_save_from_;  // the track the save picker writes out
  // The line over play at each stage's start and each boss's coming and end: ahead or behind the ghost.
  struct GhostLine {
    std::string title, detail;
    int tone = 0;  // 1 ahead, -1 behind, 0 level or not known
    uint64_t at_ns = 0;
  } ghost_line_;
  size_t ghost_splits_ = 0;  // the follower's splits said so far
  uint32_t ghost_credit_ = 0;
  static constexpr uint64_t kGhostLineNs = 5'000'000'000ull;
  // A ghost races: one chosen, and the credit not a practice one (practice starts mid-game from a state of its own).
  bool ghost_on() const { return ghost_track_ != nullptr && !practising(); }
  bool ghost_line_shown() const;
  void ghost_ui_state(UiState &s) const;  // Settings > Game's row, the line over play, a ghost being made
  // The track Settings ask for now (read again when the choice, the best run or the file changed); `told`: say why
  // there is none, if there is not.
  void refresh_ghost(bool told);
  // A new board, or a new track: the follower and the view from nothing. `mid`: a credit under way (it joins at the
  // next stage, and the player is told).
  void restart_ghost();
  // The best run's track could not be made from `replay`: said, kept from being tried again.
  void best_run_failed(const std::filesystem::path &replay, const std::string &problem);
  // Around each board frame and run-ahead, and after each picture (app_loop.cpp).
  void ghost_watch();
  void ghost_after_frame();
  void ghost_paint(std::vector<uint32_t> &picture);
  void collect_ghost_job();
  void finish_ghost_job();  // the job done: its track taken, or its trouble said
  // A replay deleted: My best run is the best one left (or none), raced from the next credit.
  void ghost_replays_changed();
  // A ghost file the player gave (picked, or dropped on the window): checked, kept as the game's, and chosen. Returns
  // false (the trouble said) when it cannot be used.
  bool take_ghost_file(const std::filesystem::path &file);
  // A file dropped on the window that is meant as a ghost: named .ghost, or a ghost file's first bytes.
  static bool looks_like_ghost(const std::filesystem::path &file);
  // The replays page: the replay's ghost written where the player picks (made first when it has none).
  // `asked_now`: false for one asked for while another ghost was being made (ghost_save_next_), whose save dialog opens
  // only while the player is still on the replays page.
  void save_replay_ghost(const std::filesystem::path &replay, bool asked_now = true);
  std::filesystem::path ghost_save_next_;  // a replay to save as a ghost once the ghost being made is done
  std::string ghost_save_next_game_;       // of this game
  void write_saved_ghost(const std::filesystem::path &to);
  // The finished credit's own track beside its replay, when it was plain and followed from power-on.
  void keep_credit_ghost(const std::filesystem::path &replay, const Replay &r);
  // The ghost-screen group's (ghost_screen_selftest.cpp): before and after each board frame.
  void ghost_screen_inputs();
  void ghost_screen_after_frame();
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

  // The museum (app_museum.cpp): the game's catalogue (museum.h), taken from its cache or made by the museum's job on
  // the first visit (the sounds read first, so the music can be heard while the pictures are made), its pictures as
  // textures, and the sound playing, fed to its own stream a little ahead of the device.
  void museum_open();   // the page opened
  void museum_tick();   // once a loop
  void museum_reset();  // the game goes, or the program ends: all of it, the textures before the renderer
  void museum_play(int index);
  void museum_stop();
  void museum_feed();
  void museum_take(MuseumCatalogue cat);  // the job's catalogue, as textures and the view
  void museum_sounds_shown(const std::vector<MuseumSound> &sounds);
  const GameDesc *museum_game_ = nullptr;  // the game the museum below is of (Ui::shelf_game)
  // The set of a game other than the one at hand is read on a thread of its own, one at a time; one no longer wanted
  // is read to its end and let go.
  void museum_begin();
  void museum_start(const ibara::Roms &roms);
  bool museum_waits_ = false;  // the museum's game waits for its set
  std::future<std::shared_ptr<const ibara::Roms>> museum_load_;
  const GameDesc *museum_load_for_ = nullptr;
  MuseumJob museum_job_;
  bool museum_job_on_ = false;
  uint64_t museum_job_t0_ = 0;  // when it was started (SDL_GetTicksNS: the job's own pace is the computer's)
  std::future<std::vector<MuseumSound>> museum_early_;
  std::vector<std::future<std::vector<MuseumSound>>> museum_let_go_;
  std::vector<MuseumSound> museum_sounds_;
  std::vector<uint8_t> museum_rom_;  // the sound ROM the player reads (outlives a board started again)
  std::string museum_problem_;
  bool museum_from_cache_ = false;
  MuseumView museum_view_;
  std::unique_ptr<PhrasePlayer> museum_player_;
  bool museum_chip_loops_ = false;  // the piece was keyed on with the loop bit
  uint64_t museum_given_ = 0;       // samples given to the stream since it started (its loops counted on)
  uint64_t museum_pass_ = 0;        // where the pass under way began, in those samples
  bool museum_ended_ = false;       // nothing more to give: it plays out what is queued
  std::vector<int16_t> museum_recent_;  // the last second given, for the meter
  std::vector<int16_t> museum_first_;   // the first samples given of the sound playing (the self-test reads them)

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
  enum class PickFor { kRomZip, kRomFolder, kScoresFile, kScoresFolder, kExport, kChallenge, kGhostFile, kGhostSave };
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
  void poke(const char *why = "a change");  // something changed: draw for the next moment
  const char *poke_why_ = "";   // what the last poke was for
  // While the self-test watches the loop idle: what each picture was drawn for, and the events that came (idle-redraw
  // says them, so a failure names what kept the menu awake).
  std::map<std::string, uint64_t> wake_counts_;
  // Loops in which events came and none could change what is shown (event_shows): the PC's devices and screens wake
  // the idle wait for them, a loop each, with nothing drawn. The self-test's idle steps leave them out of their count.
  uint64_t quiet_loops_ = 0;
  bool quiet_wake_ = false;  // this loop's events: some came, none it shows (pump_events); counted if nothing is drawn
  bool wants_draw(int ran);
  void wait_idle();
  // The window out of sight (minimised, hidden, covered whole): nothing is drawn, the board and its sound go on, its
  // frames paced by the board's clock alone; back in sight, drawn at once.
  bool hidden_ = false;
  void window_seen(const SDL_Event &e);
  bool idle_waits() const;      // the loop may wait (not under --selftest, but for its idle steps)
  uint64_t boot_hold_frame() const;  // behind the menus the board runs to here, then waits for Play

  // What the loop's parts cost (loop_cost.h): measured while the self-test asks (the light-frame group).
  LoopCost cost_;
};

}  // namespace rg
