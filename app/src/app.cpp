// The program (app.h): its start and end, the window, its renderer and the type and sound in it, and the settings
// put to work. The rest by what it does: app_loop.cpp (the loop and the board's frames), app_events.cpp (input and
// the menus' actions), app_game.cpp (a game started and stopped), app_present.cpp (the picture made and shown).
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app_parts.h"
#include "ink_log.h"
#include "log_info.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "practice_state.h"
#include "replay_seek.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

namespace {

// SDL's own warnings and errors, in the log too (as SDL would put them out anyway).
SDL_LogOutputFunction g_sdl_log = nullptr;
void *g_sdl_log_data = nullptr;
void SDLCALL sdl_log(void *, int category, SDL_LogPriority priority, const char *message) {
  if (priority >= SDL_LOG_PRIORITY_WARN && message)
    runlog::line(std::string("SDL ") + (priority >= SDL_LOG_PRIORITY_ERROR ? "error: " : "warning: ") + message);
  if (g_sdl_log) g_sdl_log(g_sdl_log_data, category, priority, message);
}

}  // namespace

using namespace app_parts;

App::App(Options options) : opt_(std::move(options)) {}

App::~App() {
  // Everything made from SDL goes before the renderer, and the renderer before SDL itself.
  art_job_.cancel();
  museum_reset();  // its job stopped, its textures gone before the renderer
  if (save_job_.valid()) save_job_.wait();  // a state being written is finished
  // Practice's workers stopped and its textures let go. A start let go cannot be stopped (practice.h): while one is
  // still being made the window goes first, so the program is gone for the player while it is waited for.
  practice_retire();
  bool busy = false;
  for (const auto &p : practice_retired_) busy = busy || p->busy();
  if (busy && window_) SDL_HideWindow(window_);
  practice_retired_.clear();
  st_.reset();
  ui_.reset();
  gadget_window_.close();  // the gadgets' window closes with the game's
  if (gadget_tex_) SDL_DestroyTexture(gadget_tex_);
  if (gadget_preview_) SDL_DestroyTexture(gadget_preview_);
  replay_seek_.reset();  // its worker stops within a frame
  machine_.reset();
  for (SDL_Texture *&t : slot_tex_)
    if (t) SDL_DestroyTexture(t), t = nullptr;
  if (replay_tex_) SDL_DestroyTexture(replay_tex_);
  input_.close();
  audio_.close();
  text_.release();
  art_.release();
  cards_.release();
  play_canvas_.release();
  screen_.release();
  if (preview_) SDL_DestroyTexture(preview_);
  if (preview_half_) SDL_DestroyTexture(preview_half_);
  if (game_tex_) SDL_DestroyTexture(game_tex_);
  if (still_tex_) SDL_DestroyTexture(still_tex_);
  if (canvas_) SDL_DestroyTexture(canvas_);
  if (renderer_) SDL_DestroyRenderer(renderer_);
  if (window_) SDL_DestroyWindow(window_);
  SDL_Quit();
  if (g_sdl_log) SDL_SetLogOutputFunction(g_sdl_log, g_sdl_log_data);
  g_sdl_log = nullptr;
  // The log's last line: a clean exit as such; a start that ended on an error has said it.
  if (exit_code_ == 0)
    runlog::close("exit: clean, the program ends normally");
  else if (exit_code_ > 0)
    runlog::close("exit: the program ends with exit code " + std::to_string(exit_code_));
  else
    runlog::close();
}

std::string App::init_sdl() {
  auto fail = [](std::string why) {
    warn(why);
    return why;
  };
  SDL_SetHint(SDL_HINT_APP_NAME, "Rose Garden");
  // The pads are updated by the loop itself (App::pump_events, once a loop; App::wait_idle, every few ms at rest): SDL
  // would update them in its own wait every millisecond while one is open, a few percent of a core in a menu at rest.
  SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");
  if (selftest_mode()) {
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");  // no sound device is opened
    // The self-test's window is hidden, so it never has the focus: SDL would drop the virtual pad's presses.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  }
  if (!g_sdl_log) {
    SDL_GetLogOutputFunction(&g_sdl_log, &g_sdl_log_data);
    SDL_SetLogOutputFunction(sdl_log, nullptr);
  }
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
    return fail(std::string("SDL could not start: ") + SDL_GetError());
  }
  runlog::log_sdl();
  runlog::log_displays();
  // The screens: the system's, or under --selftest a made-up set (its window never shows or moves on a real one).
  static MadeUpScreens one_screen;
  if (one_screen.set.empty()) {
    ScreenInfo s;
    s.id = 1;
    s.name = "Rose Garden self-test screen";
    s.bounds = s.usable = {0, 0, 1920, 1080};
    s.mode_w = 1920;
    s.mode_h = 1080;
    s.refresh = 60;
    s.primary = true;
    one_screen.set = {s};
  }
  screen_list_ = opt_.screens ? opt_.screens : selftest_mode() ? &one_screen : &system_screens();
  refresh_screens();
  // The window opens hidden, on the screen chosen (else where the system puts it), at a size that fits that screen;
  // it shows once it is full screen there (apply_window), so it never shows on another first.
  const int chosen = find_screen(settings_.screen, screens_);
  int w = 1280, h = 720;
  {
    int at = chosen;
    for (size_t i = 0; i < screens_.size() && at < 0; ++i)
      if (screens_[i].primary) at = static_cast<int>(i);
    if (at >= 0) {
      const SDL_Point size = window_size_for(screens_[static_cast<size_t>(at)]);
      w = size.x;
      h = size.y;
    }
  }
  window_size_ = {w, h};
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
  if (selftest_mode()) {
    window_ = SDL_CreateWindow("Rose Garden", 1280, 720, flags);  // hidden, wherever: the screens are made up
  } else {
    const SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Rose Garden");
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(flags));
    if (chosen >= 0) {
      const SDL_DisplayID d = screens_[static_cast<size_t>(chosen)].id;
      SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(d));
      SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(d));
    }
    window_ = SDL_CreateWindowWithProperties(p);
    SDL_DestroyProperties(p);
  }
  if (!window_) {
    return fail(std::string("cannot open a window: ") + SDL_GetError());
  }
  runlog::stage("window", "window made, " + std::to_string(w) + " x " + std::to_string(h) +
                              (selftest_mode() ? " (hidden: a self-test)" : ""));
  renderer_ = SDL_CreateRenderer(window_, nullptr);
  if (!renderer_) {
    return fail(std::string("cannot draw in the window: ") + SDL_GetError());
  }
  runlog::log_renderer(renderer_);
  runlog::stage("renderer", std::string("renderer ready (") + SDL_GetRendererName(renderer_) + ")");
  if (selftest_mode()) SDL_SetRenderVSync(renderer_, 0);  // as fast as it goes: nobody is watching
  // Borderless full screen by default (docs/spec/app.md), on the screen chosen; F11 or Alt+Enter switches to a window
  // and back. Under --selftest the window is only asked for (window_asks_) and stays hidden.
  apply_window("start");
  if (!selftest_mode()) SDL_ShowWindow(window_);
  game_tex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kGameWidth,
                                kGameHeight);
  if (!game_tex_) {
    return fail(std::string("cannot make the game's texture: ") + SDL_GetError());
  }
  SDL_SetTextureScaleMode(game_tex_, SDL_SCALEMODE_NEAREST);
  upright_.assign(static_cast<size_t>(kGameWidth) * kGameHeight, 0);
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);

  const std::filesystem::path assets = program_dir() / "assets";
  if (std::string e = text_.init(renderer_, assets / "fonts"); !e.empty()) warn(e + "; using plain type");
  const bool sound = audio_.open();
  if (!sound) warn(std::string("no sound: ") + SDL_GetError());
  runlog::log_audio(audio_.device());
  runlog::stage("sound", sound ? "sound open" : "no sound: the program goes on without it");
  ui_ = std::make_unique<Ui>(renderer_, text_, art_, audio_, settings_);
  ui_->load_legal(assets / "legal");
  if (!ui_->legal_ok()) warn("the licence texts are missing from " + path_to_utf8(assets / "legal"));
  runlog::stage("menus", std::string("menus ready") + (text_.ok() ? "" : " (in plain type: the fonts are missing)"));
  return {};
}

void App::apply_settings(bool first) {
  set_language(settings_.language);
  audio_.set_master(static_cast<float>(settings_.master_volume) / 100.0f);
  audio_.set_ui_enabled(settings_.interface_sounds);
  apply_game_sound();
  queue_target_ = settings_.latency_ms * 16.0;
  input_.set_controls(settings_.controls);
  gadget_dirty_ = true;  // the gadgets' screen shows the settings and the language as they are now
  if (!first) apply_window();
  if (mode_ == Mode::kMessage && message_make_) message_ = message_make_();
}

void App::apply_game_sound() {
  audio_.set_game(game_ ? game_->sound_gain : 1.0f, static_cast<float>(settings_.volume_of(game_id())) / 100.0f);
}

void App::save_settings_now() {
  // A screen not yet kept is not written: a start after a crash or a quit meanwhile opens on the screen before.
  Settings s = settings_;
  if (keep_.on) s.screen = keep_.before;
  if (std::string e = save_settings(opt_.data, s); !e.empty()) {
    warn(e);
    if (st_) st_->settings_error = e;
  }
}

float App::ui_now() const {
  if (selftest_mode()) return static_cast<float>(ui_frames_) / 60.0f;  // a run that repeats: 60 frames a second
  return static_cast<float>(static_cast<double>(SDL_GetTicksNS() - start_ns_) / 1e9);
}

}  // namespace rg
