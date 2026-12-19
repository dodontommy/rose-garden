// RoseGarden.exe: the window, the loop, and the machine in it (docs/spec/app.md).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "audio.h"
#include "data_dir.h"
#include "draw.h"
#include "input.h"
#include "machine.h"
#include "romset.h"
#include "screens.h"
#include "text.h"

namespace rg {

struct Options {
  std::optional<std::filesystem::path> game;
  std::filesystem::path data;
  std::optional<std::filesystem::path> selftest;  // OUT folder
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

 private:
  enum class Screen { kMessage, kGame };

  bool init_sdl();
  // Reads and checks the set; on success starts the game, otherwise shows what is wrong (and prints it on stderr).
  // Returns true if the game started.
  bool open_rom_set(const std::filesystem::path &path);
  void start_game(RomFiles files);
  void show_message(Message m);
  void pump_events();
  int frames_due();
  void run_frame();
  void update_picture();
  void render();   // into the canvas, which stays the render target
  void present();  // the canvas onto the window
  bool ensure_canvas();
  void toggle_fullscreen();
  void save_eeprom_now();
  std::optional<Eeprom> startup_eeprom();
  void shutdown_game();
  float message_seconds() const;

  // The self-test (app_selftest.cpp).
  struct SelfTest;
  void selftest_begin();
  void selftest_before_frame(uint64_t frame);
  void selftest_after_frame(uint64_t frame);
  int selftest_finish();
  int selftest_bad_set_exit();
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
  SDL_FRect game_rect_{};  // where the picture went on the canvas
  std::vector<uint32_t> upright_;

  Text text_;
  Backdrop backdrop_;
  Audio audio_;
  Input input_;

  std::unique_ptr<ibara::Machine> machine_;
  std::vector<int16_t> sound_;
  std::optional<Eeprom> saved_eeprom_;  // what saves/eeprom.nv holds, as far as this run knows
  uint64_t frames_since_save_check_ = 0;

  Screen screen_ = Screen::kMessage;
  Message message_;
  bool message_fit_ = false;  // the last message drawn fitted whole (draw_message)
  uint64_t message_shown_ns_ = 0;
  bool quit_ = false;
  bool fullscreen_ = false;

  // Pacing: emulated frames follow a clock at the board's rate, nudged by at most half a percent to keep the
  // queued sound near its target, so sound and picture stay in step without a change of pitch.
  uint64_t last_tick_ns_ = 0;
  double frame_credit_ = 0;
  double queued_avg_ = 0;

  std::unique_ptr<SelfTest> st_;
};

}  // namespace rg
