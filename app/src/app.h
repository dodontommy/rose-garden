// RoseGarden.exe: the window, the loop, the menus and the machine in them (docs/spec/app.md).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "art.h"
#include "audio.h"
#include "data_dir.h"
#include "draw.h"
#include "games.h"
#include "hud.h"
#include "input.h"
#include "machine.h"
#include "romset.h"
#include "screens.h"
#include "settings.h"
#include "text.h"
#include "ui.h"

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
  std::optional<Eeprom> saved_at_exit;  // the EEPROM the first start saved as it ended
  int volume_written = -1;              // the master volume the first start set and wrote
  bool first_start_per_game = false;    // its EEPROM in <data>/ibara/saves and not in <data>/saves
};

struct Options {
  std::optional<std::filesystem::path> game;
  std::filesystem::path data;
  std::optional<std::filesystem::path> selftest;  // OUT folder
  // The self-test runs the program several times in one process (app_selftest.cpp): which start this is.
  int selftest_phase = 0;
  SelftestLog *log = nullptr;
};

// Returns an error text, or an empty string with `out` filled.
std::string parse_options(int argc, char **argv, Options &out);

// The self-test: every start it makes, then OUT/selftest.json. Returns the exit code.
int run_selftest(const Options &options);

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

  bool init_sdl();
  // Reads and checks the set; on success starts the game, otherwise shows what is wrong (and prints it on stderr).
  // Returns true if the game started.
  bool open_rom_set(const std::filesystem::path &path);
  void start_machine(ibara::Roms roms);
  void restart_machine();  // power the board off and on again, from the saved EEPROM
  void show_message(std::function<Message()> make);
  void pump_events();
  void menu_event(const SDL_Event &e);
  void poll_pad_directions();
  int frames_due();
  void run_frame(bool live);
  void update_picture();
  void render();   // into the canvas, which stays the render target
  void present();  // the canvas onto the window
  bool ensure_canvas();
  void set_fullscreen(bool on);
  void save_eeprom_now();
  std::optional<Eeprom> startup_eeprom();
  void shutdown_game();
  float message_seconds() const;
  void handle_actions();
  void apply_settings(bool first);
  void save_settings_now();
  void pause();
  void collect_art();
  UiState ui_state() const;
  float ui_now() const;
  std::string game_id() const { return game_ ? game_->id : default_game().id; }

  // The self-test (app_selftest.cpp).
  struct SelfTest;
  void selftest_begin();
  void selftest_tick();  // once a loop, before the frame
  void selftest_after_frame(uint64_t frame);
  void selftest_finish();
  int selftest_bad_set_exit();
  bool shoot(const std::string &file, std::string &note);  // renders, reads the canvas back, writes OUT/file
  // type-game-glyphs: every alphabet of the game set by GameType on the canvas, each glyph checked against the
  // pixels it was cut from; writes OUT/file. Returns whether every check held.
  bool type_specimen(const std::string &file, std::string &note);
  // type-title-menu: the title menu in English and in Japanese side by side; writes OUT/file.
  bool title_both_languages(const std::string &file, std::string &note);
  // Reads the canvas back. Returns false on failure.
  bool read_canvas(std::vector<uint8_t> &rgb, int &w, int &h);
  bool write_png(const std::filesystem::path &path, const std::vector<uint8_t> &rgb, int w, int h);

  Options opt_;
  bool selftest_mode() const { return opt_.selftest.has_value(); }

  SDL_Window *window_ = nullptr;
  SDL_Renderer *renderer_ = nullptr;
  SDL_Texture *canvas_ = nullptr;
  int canvas_w_ = 0, canvas_h_ = 0;
  SDL_Texture *game_tex_ = nullptr;  // 240 x 320, the upright picture
  SDL_Texture *game_big_ = nullptr;  // the picture at a whole-number scale, then smoothed down to fit
  int big_scale_ = 0;
  SDL_FRect game_rect_{};  // where the picture goes on the canvas (before it is turned for the rotation setting)
  std::vector<uint32_t> upright_;
  bool game_drawn_ = false;

  Settings settings_;
  Text text_;
  Backdrop backdrop_;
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

  Mode mode_ = Mode::kMessage;
  Message message_;
  std::function<Message()> message_make_;  // rebuilds the message (in another language)
  bool message_fit_ = false;               // the last message drawn fitted whole (draw_message)
  uint64_t message_shown_ns_ = 0;
  bool quit_ = false;
  bool fullscreen_ = false;

  // Menu time, and held pad directions repeating.
  uint64_t start_ns_ = 0, ui_frames_ = 0;
  int held_dir_ = -1;
  float held_next_ = 0;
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
};

}  // namespace rg
