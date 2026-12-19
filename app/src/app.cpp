#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "power_on_clock.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr const char *kUsage = "usage: RoseGarden --game PATH [--data DIR] [--selftest OUT]";

// Sound to keep queued: 50 ms at the chip's 16,000 Hz.
constexpr double kQueueTarget = 800;

void warn(const std::string &s) { std::fprintf(stderr, "RoseGarden: %s\n", s.c_str()); }

}  // namespace

std::string parse_options(int argc, char **argv, Options &out) {
  bool data = false;
  for (int i = 1; i < argc; ++i) {
    const std::string name = argv[i];
    if (name != "--game" && name != "--data" && name != "--selftest") return "unknown option `" + name + "`; " + kUsage;
    if (i + 1 >= argc) return "option " + name + " needs a value; " + kUsage;
    const std::filesystem::path value = path_from_utf8(argv[++i]);
    if (name == "--game") {
      if (out.game) return "option --game given twice";
      out.game = value;
    } else if (name == "--data") {
      if (data) return "option --data given twice";
      out.data = value;
      data = true;
    } else {
      if (out.selftest) return "option --selftest given twice";
      out.selftest = value;
    }
  }
  if (!data) out.data = default_data_dir();
  return {};
}

App::App(Options options) : opt_(std::move(options)) {}

App::~App() {
  // Everything made from SDL goes before the renderer, and the renderer before SDL itself.
  st_.reset();
  machine_.reset();
  input_.close();
  audio_.close();
  text_.release();
  backdrop_.release();
  if (game_big_) SDL_DestroyTexture(game_big_);
  if (game_tex_) SDL_DestroyTexture(game_tex_);
  if (canvas_) SDL_DestroyTexture(canvas_);
  if (renderer_) SDL_DestroyRenderer(renderer_);
  if (window_) SDL_DestroyWindow(window_);
  SDL_Quit();
}

bool App::init_sdl() {
  SDL_SetHint(SDL_HINT_APP_NAME, "Rose Garden");
  if (selftest_mode()) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");  // no sound device is opened
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
    warn(std::string("SDL could not start: ") + SDL_GetError());
    return false;
  }
  int w = 1280, h = 720;
  if (const SDL_DisplayID display = SDL_GetPrimaryDisplay()) {
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(display, &usable)) {
      w = std::max(960, usable.w * 3 / 4);
      h = std::max(540, usable.h * 3 / 4);
    }
  }
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
  window_ = SDL_CreateWindow("Rose Garden", w, h, flags);
  if (!window_) {
    warn(std::string("cannot open a window: ") + SDL_GetError());
    return false;
  }
  renderer_ = SDL_CreateRenderer(window_, nullptr);
  if (!renderer_) {
    warn(std::string("cannot draw in the window: ") + SDL_GetError());
    return false;
  }
  SDL_SetRenderVSync(renderer_, selftest_mode() ? 0 : 1);
  if (!selftest_mode()) {
    // Borderless full screen by default (docs/spec/app.md); F11 or Alt+Enter switches to a window.
    SDL_SetWindowFullscreenMode(window_, nullptr);
    fullscreen_ = SDL_SetWindowFullscreen(window_, true);
    SDL_ShowWindow(window_);
  }
  game_tex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kGameWidth,
                                kGameHeight);
  if (!game_tex_) {
    warn(std::string("cannot make the game's texture: ") + SDL_GetError());
    return false;
  }
  SDL_SetTextureScaleMode(game_tex_, SDL_SCALEMODE_NEAREST);
  upright_.assign(static_cast<size_t>(kGameWidth) * kGameHeight, 0);

  const char *base = SDL_GetBasePath();
  const std::filesystem::path fonts = path_from_utf8(base ? base : "") / "assets" / "fonts";
  if (std::string e = text_.init(renderer_, fonts); !e.empty()) warn(e + "; using plain type");
  if (!audio_.open()) warn(std::string("no sound: ") + SDL_GetError());
  return true;
}

void App::show_message(Message m) {
  message_ = std::move(m);
  message_shown_ns_ = SDL_GetTicksNS();
  screen_ = Screen::kMessage;
  if (!selftest_mode()) SDL_ShowCursor();
}

float App::message_seconds() const {
  // The self-test pictures the screen once it has settled.
  if (selftest_mode()) return 10.0f;
  return static_cast<float>(static_cast<double>(SDL_GetTicksNS() - message_shown_ns_) / 1e9);
}

bool App::open_rom_set(const std::filesystem::path &path) {
  std::error_code ec;
  std::filesystem::path full = std::filesystem::absolute(path, ec);
  if (ec) full = path;
  const std::string shown = path_to_utf8(full.lexically_normal().make_preferred());
  // Say what is happening while the set is read (a second or two for the zip).
  show_message(reading_message(shown));
  message_shown_ns_ = 0;  // already settled: it is shown for one frame
  render();
  present();
  RomSetResult r = read_rom_set(path);
  if (!r.problems.empty()) {
    std::fprintf(stderr, "RoseGarden: the ROM set %s cannot be played:\n%s", shown.c_str(),
                 describe(r.problems).c_str());
    std::vector<std::pair<std::string, std::string>> rows;
    for (const RomProblem &p : r.problems) rows.emplace_back(p.file, p.what);
    show_message(bad_rom_set_message(shown, rows));
    return false;
  }
  start_game(std::move(r.files));
  return true;
}

std::optional<Eeprom> App::startup_eeprom() {
  std::string warning;
  std::optional<Eeprom> e = load_eeprom(opt_.data, warning);
  if (!warning.empty()) warn(warning);
  return e;
}

void App::start_game(RomFiles files) {
  shutdown_game();
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) warn(e);
  if (selftest_mode() && !SDL_getenv("IBARA_CLOCK")) clock = {2026, 12, 18, 6, 12, 0, 0};  // a run that repeats
  ibara::Roms roms = ibara::Roms::from_files(std::move(files.data[0]), std::move(files.data[1]),
                                             std::move(files.data[2]), files.data[3]);
  machine_ = std::make_unique<ibara::Machine>(std::move(roms), clock);
  machine_->set_sound_recording(true);
  saved_eeprom_ = startup_eeprom();
  if (saved_eeprom_) machine_->set_eeprom(*saved_eeprom_);
  frames_since_save_check_ = 0;
  std::fill(upright_.begin(), upright_.end(), 0u);
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
  audio_.clear();
  screen_ = Screen::kGame;
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  queued_avg_ = kQueueTarget;
  if (fullscreen_) SDL_HideCursor();
}

void App::save_eeprom_now() {
  if (!machine_) return;
  const Eeprom e = machine_->eeprom();
  if (saved_eeprom_ && *saved_eeprom_ == e) return;
  if (std::string err = save_eeprom(opt_.data, e); !err.empty()) {
    warn(err);
    if (st_) st_->save_error = err;
    return;
  }
  saved_eeprom_ = e;
}

void App::shutdown_game() {
  if (!machine_) return;
  save_eeprom_now();
  if (st_) st_->saved_at_exit = saved_eeprom_;
}

void App::toggle_fullscreen() {
  fullscreen_ = !fullscreen_;
  SDL_SetWindowFullscreen(window_, fullscreen_);
  if (fullscreen_ && screen_ == Screen::kGame)
    SDL_HideCursor();
  else
    SDL_ShowCursor();
}

void App::pump_events() {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    switch (e.type) {
      case SDL_EVENT_QUIT:
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit_ = true; break;
      case SDL_EVENT_KEY_DOWN:
        if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
          quit_ = true;
          break;
        }
        if (!e.key.repeat && (e.key.scancode == SDL_SCANCODE_F11 ||
                              (e.key.scancode == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)))) {
          toggle_fullscreen();
          break;
        }
        input_.handle(e);
        break;
      case SDL_EVENT_DROP_FILE:
        // A dropped ROM set is tried when no game is running.
        if (screen_ == Screen::kMessage && e.drop.data) open_rom_set(path_from_utf8(e.drop.data));
        break;
      default: input_.handle(e); break;
    }
  }
}

int App::frames_due() {
  if (selftest_mode()) return 1;  // as fast as it goes: nobody is watching
  const uint64_t now = SDL_GetTicksNS();
  double dt = static_cast<double>(now - last_tick_ns_) / 1e9;
  last_tick_ns_ = now;
  if (dt > 0.25) dt = 1.0 / kFrameRate;  // after a stall (a dragged window), carry on rather than catch up
  double rate = kFrameRate;
  if (audio_.ok()) {
    const int queued = audio_.queued();
    if (queued > 6 * kQueueTarget) {
      audio_.clear();  // far behind (after a stall): drop the backlog rather than play it late
      queued_avg_ = 0;
    } else {
      queued_avg_ += (queued - queued_avg_) * 0.05;
    }
    rate *= 1.0 + std::clamp((kQueueTarget - queued_avg_) / kQueueTarget * 0.01, -0.005, 0.005);
  }
  frame_credit_ += dt * rate;
  int n = static_cast<int>(frame_credit_);
  frame_credit_ -= n;
  if (n > 4) n = 4;
  return n;
}

void App::run_frame() {
  input_.apply(*machine_);
  machine_->run_frame();
  sound_.clear();
  machine_->take_sound(sound_);
  if (!audio_.push(sound_) && st_) st_->push_failed = true;
  if (selftest_mode() && audio_.queued() > 16000) audio_.clear();  // the dummy device plays in real time
  if (++frames_since_save_check_ >= 300) {  // the scores, a few seconds after the game writes them
    frames_since_save_check_ = 0;
    save_eeprom_now();
  }
}

void App::update_picture() {
  // The board draws 320 x 240; MAME shows it turned 270 degrees (ROT270), so the player sees it upright, 240 x 320:
  // the board's right edge is the top of the picture.
  const std::vector<uint32_t> &src = machine_->screen();
  constexpr int SW = ibara::Machine::kScreenWidth;
  for (int y = 0; y < kGameHeight; ++y)
    for (int x = 0; x < kGameWidth; ++x)
      upright_[static_cast<size_t>(y) * kGameWidth + x] = src[static_cast<size_t>(x) * SW + (SW - 1 - y)];
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
}

bool App::ensure_canvas() {
  // Called with the window as the render target. The self-test pictures what a 1920 x 1080 display shows.
  int w = 1920, h = 1080;
  if (!selftest_mode() && !SDL_GetCurrentRenderOutputSize(renderer_, &w, &h)) return false;
  if (w <= 0 || h <= 0) return false;
  if (!canvas_ || w != canvas_w_ || h != canvas_h_) {
    if (canvas_) SDL_DestroyTexture(canvas_);
    canvas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    canvas_w_ = w;
    canvas_h_ = h;
    if (!canvas_) return false;
    SDL_SetTextureScaleMode(canvas_, SDL_SCALEMODE_NEAREST);
  }
  return true;
}

void App::render() {
  SDL_SetRenderTarget(renderer_, nullptr);
  if (!ensure_canvas()) return;
  if (screen_ == Screen::kGame) {
    // Fit: as large as the screen allows, upright, centred. Sharp pixels: scaled up by a whole number with no
    // smoothing, then smoothed only for the last fraction, so every pixel keeps the same size.
    const float W = static_cast<float>(canvas_w_), H = static_cast<float>(canvas_h_);
    const float scale = std::min(W / kGameWidth, H / kGameHeight);
    const int k = std::max(1, static_cast<int>(std::ceil(scale - 1e-4f)));
    if (k != big_scale_) {
      if (game_big_) SDL_DestroyTexture(game_big_);
      game_big_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, kGameWidth * k,
                                    kGameHeight * k);
      big_scale_ = k;
      if (game_big_) SDL_SetTextureScaleMode(game_big_, SDL_SCALEMODE_LINEAR);
    }
    if (game_big_) {
      SDL_SetRenderTarget(renderer_, game_big_);
      SDL_RenderTexture(renderer_, game_tex_, nullptr, nullptr);
    }
    SDL_SetRenderTarget(renderer_, canvas_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    const float gw = std::floor(kGameWidth * scale), gh = std::floor(kGameHeight * scale);
    game_rect_ = {std::floor((W - gw) / 2), std::floor((H - gh) / 2), gw, gh};
    SDL_RenderTexture(renderer_, game_big_ ? game_big_ : game_tex_, nullptr, &game_rect_);
  } else {
    SDL_SetRenderTarget(renderer_, canvas_);
    message_fit_ = draw_message(renderer_, text_, backdrop_, canvas_w_, canvas_h_, message_, message_seconds());
  }
}

void App::present() {
  SDL_SetRenderTarget(renderer_, nullptr);
  if (canvas_) {
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
    if (w == canvas_w_ && h == canvas_h_) {
      SDL_RenderTexture(renderer_, canvas_, nullptr, nullptr);
    } else {
      // The self-test's canvas is 1920 x 1080 whatever the hidden window is: show it fitted.
      const float s = std::min(static_cast<float>(w) / canvas_w_, static_cast<float>(h) / canvas_h_);
      const SDL_FRect dst{(w - canvas_w_ * s) / 2, (h - canvas_h_ * s) / 2, canvas_w_ * s, canvas_h_ * s};
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
      SDL_RenderClear(renderer_);
      SDL_RenderTexture(renderer_, canvas_, nullptr, &dst);
    }
  }
  SDL_RenderPresent(renderer_);
}

int App::run() {
  if (selftest_mode() && !opt_.game) {
    warn("--selftest needs --game");
    return 2;
  }
  if (!init_sdl()) return 1;
  std::error_code ec;
  std::filesystem::create_directories(opt_.data / "saves", ec);
  if (ec) warn("cannot make the data folder " + path_to_utf8(opt_.data) + ": " + ec.message());

  if (selftest_mode()) selftest_begin();
  if (opt_.game) {
    if (!open_rom_set(*opt_.game) && selftest_mode()) return selftest_bad_set_exit();
  } else {
    show_message(no_rom_set_message());
  }

  while (!quit_) {
    if (st_ && machine_) selftest_before_frame(machine_->frame() + 1);
    pump_events();
    if (quit_) break;
    int ran = 0;
    if (screen_ == Screen::kGame && machine_) {
      for (int n = frames_due(); n > 0; --n, ++ran) run_frame();
      if (ran) update_picture();
    }
    render();
    if (st_ && ran) selftest_after_frame(machine_->frame());
    present();
    // Without vsync the loop would spin: rest a little when there was nothing to run.
    if (!selftest_mode() && ran == 0) SDL_DelayNS(screen_ == Screen::kGame ? 1'000'000 : 4'000'000);
  }
  shutdown_game();
  if (st_) return selftest_finish();
  return 0;
}

}  // namespace rg
