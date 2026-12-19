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

void warn(const std::string &s) { std::fprintf(stderr, "RoseGarden: %s\n", s.c_str()); }

// The direction a pad is held in: d-pad or left stick past half its travel. -1 none, 0 up, 1 down, 2 left, 3 right.
int pad_direction(SDL_Gamepad *pad) {
  if (!pad) return -1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) return 0;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) return 1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) return 2;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) return 3;
  const int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  constexpr int kOn = 16384;
  if (std::abs(y) >= std::abs(x)) {
    if (y < -kOn) return 0;
    if (y > kOn) return 1;
  } else {
    if (x < -kOn) return 2;
    if (x > kOn) return 3;
  }
  return -1;
}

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
  art_job_.cancel();
  st_.reset();
  ui_.reset();
  machine_.reset();
  input_.close();
  audio_.close();
  text_.release();
  backdrop_.release();
  art_.release();
  if (game_big_) SDL_DestroyTexture(game_big_);
  if (game_tex_) SDL_DestroyTexture(game_tex_);
  if (canvas_) SDL_DestroyTexture(canvas_);
  if (renderer_) SDL_DestroyRenderer(renderer_);
  if (window_) SDL_DestroyWindow(window_);
  SDL_Quit();
}

bool App::init_sdl() {
  SDL_SetHint(SDL_HINT_APP_NAME, "Rose Garden");
  if (selftest_mode()) {
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");  // no sound device is opened
    // The self-test's window is hidden, so it never has the focus: SDL would drop the virtual pad's presses.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  }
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
    fullscreen_ = settings_.fullscreen && SDL_SetWindowFullscreen(window_, true);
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
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);

  const char *base = SDL_GetBasePath();
  const std::filesystem::path assets = path_from_utf8(base ? base : "") / "assets";
  if (std::string e = text_.init(renderer_, assets / "fonts"); !e.empty()) warn(e + "; using plain type");
  if (!audio_.open()) warn(std::string("no sound: ") + SDL_GetError());
  ui_ = std::make_unique<Ui>(renderer_, text_, backdrop_, art_, audio_, settings_);
  ui_->load_legal(assets / "legal");
  if (!ui_->legal_ok()) warn("the licence texts are missing from " + path_to_utf8(assets / "legal"));
  return true;
}

void App::apply_settings(bool first) {
  set_language(settings_.language);
  audio_.set_master(static_cast<float>(settings_.master_volume) / 100.0f);
  audio_.set_ui_enabled(settings_.interface_sounds);
  queue_target_ = settings_.latency_ms * 16.0;
  if (!first && !selftest_mode() && settings_.fullscreen != fullscreen_) set_fullscreen(settings_.fullscreen);
  if (mode_ == Mode::kMessage && message_make_) message_ = message_make_();
}

void App::save_settings_now() {
  if (std::string e = save_settings(opt_.data, settings_); !e.empty()) {
    warn(e);
    if (st_) st_->settings_error = e;
  }
}

float App::ui_now() const {
  if (selftest_mode()) return static_cast<float>(ui_frames_) / 60.0f;  // a run that repeats: 60 frames a second
  return static_cast<float>(static_cast<double>(SDL_GetTicksNS() - start_ns_) / 1e9);
}

void App::show_message(std::function<Message()> make) {
  message_make_ = std::move(make);
  message_ = message_make_();
  message_shown_ns_ = SDL_GetTicksNS();
  mode_ = Mode::kMessage;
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
  show_message([shown] { return reading_message(shown); });
  message_shown_ns_ = 0;  // already settled: it is shown for one frame
  render();
  present();
  RomSetResult r = read_rom_set(path);
  if (!r.problems.empty()) {
    std::fprintf(stderr, "RoseGarden: the ROM set %s cannot be played:\n%s", shown.c_str(), describe(r.problems).c_str());
    const std::vector<RomProblem> problems = r.problems;
    show_message([shown, problems] {
      std::vector<std::pair<std::string, std::string>> rows;
      for (const RomProblem &p : problems) rows.emplace_back(p.file, describe(p, language()));
      return bad_rom_set_message(shown, rows);
    });
    return false;
  }
  game_ = r.game;
  set_shown_ = shown;
  if (std::string e = make_game_dirs(opt_.data, game_->id); !e.empty()) warn(e);
  ibara::Roms roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                             std::move(r.files.data[2]), r.files.data[3]);
  r = RomSetResult{};
  // The menus' art, from a copy of the machine on a worker thread (or the cache it left last time).
  art_.release();
  art_job_.start(*game_, roms, game_dir(opt_.data, game_->id) / "cache");
  start_machine(std::move(roms));
  mode_ = Mode::kMenu;
  ui_->open(settings_.first_run_done ? Page::kTitle : Page::kWelcome);
  if (!selftest_mode()) SDL_ShowCursor();
  return true;
}

std::optional<Eeprom> App::startup_eeprom() {
  std::string warning;
  std::optional<Eeprom> e = load_eeprom(eeprom_path(opt_.data, game_id()), warning);
  if (!warning.empty()) warn(warning);
  return e;
}

void App::start_machine(ibara::Roms roms) {
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) warn(e);
  if (selftest_mode() && !SDL_getenv("IBARA_CLOCK")) clock = {2026, 12, 18, 6, 12, 0, 0};  // a run that repeats
  machine_ = std::make_unique<ibara::Machine>(std::move(roms), clock);
  machine_->set_sound_recording(true);
  saved_eeprom_ = startup_eeprom();
  if (saved_eeprom_) machine_->set_eeprom(*saved_eeprom_);
  if (st_) st_->eeprom_at_start = saved_eeprom_;
  frames_since_save_check_ = 0;
  std::fill(upright_.begin(), upright_.end(), 0u);
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
  game_drawn_ = false;
  audio_.clear();
  input_.release_forced();
  test_frames_ = 0;
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  queued_avg_ = queue_target_;
}

void App::restart_machine() {
  if (!machine_) return;
  save_eeprom_now();
  ibara::Roms roms = machine_->roms();
  machine_.reset();
  start_machine(std::move(roms));
}

void App::save_eeprom_now() {
  if (!machine_) return;
  const Eeprom e = machine_->eeprom();
  if (saved_eeprom_ && *saved_eeprom_ == e) return;
  if (std::string err = save_eeprom(eeprom_path(opt_.data, game_id()), e); !err.empty()) {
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

void App::set_fullscreen(bool on) {
  fullscreen_ = on;
  if (!selftest_mode()) SDL_SetWindowFullscreen(window_, on);
  if (fullscreen_ && mode_ == Mode::kGame)
    SDL_HideCursor();
  else
    SDL_ShowCursor();
}

void App::pause() {
  mode_ = Mode::kMenu;
  // The stage and the score the game shows, for the pause menu (read once: the board is stopped under it).
  hud_ = machine_ ? find_hud(machine_->work_ram()) : HudText{};
  ui_->open(Page::kPause);
  input_.release_keys();
  SDL_ShowCursor();
}

void App::menu_event(const SDL_Event &e) {
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
      const SDL_Scancode sc = e.key.scancode;
      Nav n;
      switch (sc) {
        case SDL_SCANCODE_UP: case SDL_SCANCODE_W: n = Nav::kUp; break;
        case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: n = Nav::kDown; break;
        case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: n = Nav::kLeft; break;
        case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: n = Nav::kRight; break;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_Z:
          if (e.key.repeat) return;
          n = Nav::kConfirm;
          break;
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_X:
          if (e.key.repeat) return;
          n = Nav::kBack;
          break;
        case SDL_SCANCODE_Q: case SDL_SCANCODE_PAGEUP: n = Nav::kPrevTab; break;
        case SDL_SCANCODE_E: case SDL_SCANCODE_PAGEDOWN: n = Nav::kNextTab; break;
        case SDL_SCANCODE_TAB:
          if (e.key.repeat) return;
          n = Nav::kAlt;
          break;
        default: return;
      }
      ui_->nav(n, Device::kKeyboard);
      break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
      Nav n;
      switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: n = Nav::kConfirm; break;
        case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_GUIDE: n = Nav::kBack; break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: n = Nav::kPrevTab; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: n = Nav::kNextTab; break;
        case SDL_GAMEPAD_BUTTON_NORTH: n = Nav::kAlt; break;
        default: return;  // directions are polled (poll_pad_directions), so they repeat when held
      }
      ui_->nav(n, Device::kPad);
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      SDL_Event c = e;
      SDL_ConvertEventToRenderCoordinates(renderer_, &c);
      ui_->mouse_move(c.motion.x, c.motion.y);
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      SDL_Event c = e;
      SDL_ConvertEventToRenderCoordinates(renderer_, &c);
      ui_->mouse_down(c.button.x, c.button.y, c.button.button);
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: ui_->wheel(e.wheel.y); break;
    default: break;
  }
}

void App::poll_pad_directions() {
  const float now = ui_now();
  int dir = -1;
  for (int p = 0; p < 2 && dir < 0; ++p) dir = pad_direction(input_.pad(p));
  const Nav n[4] = {Nav::kUp, Nav::kDown, Nav::kLeft, Nav::kRight};
  if (dir != held_dir_) {
    held_dir_ = dir;
    held_next_ = now + 0.38f;
    if (dir >= 0) ui_->nav(n[dir], Device::kPad);
  } else if (dir >= 0 && now >= held_next_) {
    held_next_ = now + 0.075f;
    ui_->nav(n[dir], Device::kPad);
  }
}

void App::pump_events() {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    switch (e.type) {
      case SDL_EVENT_QUIT:
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit_ = true; break;
      case SDL_EVENT_DROP_FILE:
        // A dropped ROM set is tried when no game is running.
        if (mode_ == Mode::kMessage && e.drop.data) open_rom_set(path_from_utf8(e.drop.data));
        break;
      default: {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
            (e.key.scancode == SDL_SCANCODE_F11 ||
             (e.key.scancode == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)))) {
          set_fullscreen(!fullscreen_);
          settings_.fullscreen = fullscreen_;
          save_settings_now();
          break;
        }
        // Keys and pads always reach the input (pads come and go; a key let go in a menu is let go in the game).
        const bool key_down = e.type == SDL_EVENT_KEY_DOWN;
        if (mode_ == Mode::kGame) {
          const bool menu_key = key_down && e.key.scancode == SDL_SCANCODE_ESCAPE && !e.key.repeat;
          const bool menu_pad = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                                (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE ||
                                 e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK);
          if (menu_key || menu_pad) {
            pause();
            break;
          }
          input_.handle(e);
          break;
        }
        if (!key_down) input_.handle(e);
        if (mode_ == Mode::kMenu) {
          menu_event(e);
        } else if (key_down && !e.key.repeat) {
          if (e.key.scancode == SDL_SCANCODE_ESCAPE) quit_ = true;
          if (e.key.scancode == SDL_SCANCODE_TAB) {
            settings_.language = settings_.language == Lang::kJa ? Lang::kEn : Lang::kJa;
            apply_settings(false);
            save_settings_now();
          }
        }
        break;
      }
    }
  }
  if (mode_ == Mode::kMenu) poll_pad_directions();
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
    if (queued > 6 * queue_target_) {
      audio_.clear();  // far behind (after a stall): drop the backlog rather than play it late
      queued_avg_ = 0;
    } else {
      queued_avg_ += (queued - queued_avg_) * 0.05;
    }
    rate *= 1.0 + std::clamp((queue_target_ - queued_avg_) / queue_target_ * 0.01, -0.005, 0.005);
  }
  frame_credit_ += dt * rate;
  int n = static_cast<int>(frame_credit_);
  frame_credit_ -= n;
  if (n > 4) n = 4;
  return n;
}

void App::run_frame(bool live) {
  if (test_frames_ > 0 && --test_frames_ == 0) input_.press(ibara::Button::test, false);
  if (restart_.on) {
    const uint64_t f = machine_->frame() + 1;
    using B = ibara::Button;
    input_.press(B::coin1, f >= restart_.coin_at && f < restart_.coin_at + 6);
    input_.press(B::start1, f >= restart_.start_at && f < restart_.start_at + 6);
  }
  input_.apply(*machine_, live);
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
  bool any = false;
  for (int y = 0; y < kGameHeight; ++y)
    for (int x = 0; x < kGameWidth; ++x) {
      const uint32_t p = src[static_cast<size_t>(x) * SW + (SW - 1 - y)];
      upright_[static_cast<size_t>(y) * kGameWidth + x] = p;
      any = any || (p & 0xffffff);
    }
  game_drawn_ = game_drawn_ || any;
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

UiState App::ui_state() const {
  UiState s;
  s.game = game_;
  s.set_path = set_shown_;
  s.machine_running = machine_ != nullptr;
  s.machine_frame = machine_ ? machine_->frame() : 0;
  s.game_tex = game_tex_;
  s.game_drawn = game_drawn_;
  s.game_rect = game_rect_;
  s.art_progress = art_job_.running() ? art_job_.progress() : -1.0f;
  s.restart_progress = restart_.on && machine_ ? static_cast<float>(machine_->frame()) /
                                                     static_cast<float>(std::max<uint64_t>(1, restart_.show_at))
                                               : 0.0f;
  s.pad_name = input_.pad_name();
  s.stage = hud_.stage;
  s.score = hud_.found ? hud_.score1 : -1;
  s.top = hud_.found ? hud_.top : -1;
  s.data_dir = path_to_utf8(opt_.data);
  return s;
}

void App::render() {
  SDL_SetRenderTarget(renderer_, nullptr);
  if (!ensure_canvas()) return;
  // Where the game goes: as large as the screen allows, centred, turned by the rotation setting. Sharp pixels:
  // scaled up by a whole number with no smoothing, then smoothed only for the last fraction, so every pixel keeps
  // the same size.
  const float W = static_cast<float>(canvas_w_), H = static_cast<float>(canvas_h_);
  const int rot = settings_.rotation;
  const bool side = rot == 90 || rot == 270;
  const float scale = side ? std::min(W / kGameHeight, H / kGameWidth) : std::min(W / kGameWidth, H / kGameHeight);
  const float gw = std::floor(kGameWidth * scale), gh = std::floor(kGameHeight * scale);
  game_rect_ = {std::floor((W - gw) / 2), std::floor((H - gh) / 2), gw, gh};
  if (mode_ == Mode::kGame) {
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
    SDL_RenderTextureRotated(renderer_, game_big_ ? game_big_ : game_tex_, nullptr, &game_rect_,
                             static_cast<double>(rot), nullptr, SDL_FLIP_NONE);
  } else if (mode_ == Mode::kMenu) {
    SDL_SetRenderTarget(renderer_, canvas_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    const UiState st = ui_state();
    ui_->draw(st, canvas_w_, canvas_h_, ui_now());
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

void App::collect_art() {
  if (!art_job_.done() || art_.ok() || !game_) return;
  ArtSet set = art_job_.take();
  if (!art_job_.problem().empty()) warn(art_job_.problem());
  if (set.pieces.empty()) return;
  art_.make(renderer_, set, game_->art);
  art_.appeared_at = ui_now();
  if (st_) {
    st_->art_pieces = set.pieces.size();
    st_->art_from_cache = set.from_cache;
    st_->art_problem = art_job_.problem();
    st_->art_set = std::move(set);
  }
}

void App::handle_actions() {
  if (ui_->settings_changed) {
    ui_->settings_changed = false;
    apply_settings(false);
    save_settings_now();
  }
  while (!ui_->actions.empty()) {
    const Action a = ui_->actions.front();
    ui_->actions.pop_front();
    switch (a) {
      case Action::kPlay:
      case Action::kResume:
        if (!machine_) break;
        mode_ = Mode::kGame;
        audio_.set_game_level(1);
        input_.release_keys();
        if (fullscreen_) SDL_HideCursor();
        last_tick_ns_ = SDL_GetTicksNS();
        break;
      case Action::kQuitToMenu:
        restart_machine();
        ui_->open(Page::kTitle);
        break;
      case Action::kRestartCredit:
        restart_machine();
        restart_ = {true, game_->coin_ready_frame, game_->coin_ready_frame + 60, game_->coin_ready_frame + 80};
        ui_->open(Page::kRestarting);
        break;
      case Action::kQuit: quit_ = true; break;
      case Action::kOperatorMenu:
        if (!machine_) break;
        mode_ = Mode::kGame;
        audio_.set_game_level(1);
        input_.press(ibara::Button::test, true);
        test_frames_ = 6;
        if (fullscreen_) SDL_HideCursor();
        break;
      case Action::kOpenDataFolder:
        if (!selftest_mode()) {
          std::string url = "file:///" + path_to_utf8(opt_.data);
          std::replace(url.begin(), url.end(), '\\', '/');
          if (!SDL_OpenURL(url.c_str())) warn(std::string("cannot open the data folder: ") + SDL_GetError());
        }
        break;
      case Action::kFirstRunDone:
        settings_.first_run_done = true;
        save_settings_now();
        ui_->open(Page::kTitle);
        break;
    }
  }
}

int App::run() {
  start_ns_ = SDL_GetTicksNS();
  {
    std::error_code ec;
    std::filesystem::create_directories(opt_.data, ec);
    if (ec) warn("cannot make the data folder " + path_to_utf8(opt_.data) + ": " + ec.message());
    std::string warning;
    settings_ = load_settings(opt_.data, warning);
    if (!warning.empty()) warn(warning);
    // Saves of the first versions, from before each game had a folder, belong to Ibara.
    std::string error;
    const std::string moved = carry_over_legacy_saves(opt_.data, default_game().id, error);
    if (!error.empty()) warn(error);
    if (!moved.empty()) warn(moved);
  }
  if (!init_sdl()) return 1;
  apply_settings(true);

  if (selftest_mode()) selftest_begin();
  if (opt_.game) {
    if (!open_rom_set(*opt_.game) && selftest_mode() && opt_.selftest_phase <= 1) return selftest_bad_set_exit();
  } else {
    show_message([] { return no_rom_set_message(); });
  }

  while (!quit_) {
    ++ui_frames_;
    if (st_) selftest_tick();
    pump_events();
    if (quit_) break;
    collect_art();
    int ran = 0;
    if (machine_) {
      const bool live = mode_ == Mode::kGame;
      const bool frozen = mode_ == Mode::kMenu && ui_->covers_game() && !restart_.on;
      // The board keeps running behind the title menu (silent there); it stops under the pause menu.
      audio_.set_game_level(live ? 1.0f : 0.0f);
      if (restart_.on) {
        // Restarting a credit: the board runs as fast as it goes to where it takes a coin, unseen and unheard.
        const uint64_t until = SDL_GetTicksNS() + 14'000'000;
        do {
          run_frame(false);
          ++ran;
        } while (!selftest_mode() && SDL_GetTicksNS() < until && machine_->frame() < restart_.show_at);
        audio_.clear();
        if (machine_->frame() >= restart_.show_at) {
          restart_.on = false;
          input_.release_forced();
          ui_->actions.push_back(Action::kPlay);
        }
      } else if (!frozen && !(st_ && st_->hold_machine())) {
        for (int n = frames_due(); n > 0; --n, ++ran) run_frame(live);
      }
      if (ran) update_picture();
    }
    render();
    if (st_ && ran) selftest_after_frame(machine_->frame());
    present();
    handle_actions();
    // Without vsync the loop would spin: rest a little when there was nothing to run.
    if (!selftest_mode() && ran == 0) SDL_DelayNS(mode_ == Mode::kGame ? 1'000'000 : 4'000'000);
  }
  shutdown_game();
  if (st_) selftest_finish();
  return 0;
}

}  // namespace rg
