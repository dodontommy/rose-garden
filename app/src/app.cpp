#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ink_log.h"
#include "log_info.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

void warn(const std::string &s) { runlog::warn(s); }

// The arguments as one line, each with spaces in it quoted.
std::string args_line(const std::vector<std::string> &args) {
  if (args.empty()) return "(none)";
  std::string out;
  for (const std::string &a : args) {
    if (!out.empty()) out += ' ';
    out += a.find(' ') == std::string::npos && !a.empty() ? a : "\"" + a + "\"";
  }
  return out;
}

// SDL's own warnings and errors, in the log too (as SDL would put them out anyway).
SDL_LogOutputFunction g_sdl_log = nullptr;
void *g_sdl_log_data = nullptr;
void SDLCALL sdl_log(void *, int category, SDL_LogPriority priority, const char *message) {
  if (priority >= SDL_LOG_PRIORITY_WARN && message)
    runlog::line(std::string("SDL ") + (priority >= SDL_LOG_PRIORITY_ERROR ? "error: " : "warning: ") + message);
  if (g_sdl_log) g_sdl_log(g_sdl_log_data, category, priority, message);
}

// `pattern` with its %s replaced by `arg`.
std::string fmt_one(const char *pattern, const std::string &arg) {
  std::string out = pattern;
  if (const size_t at = out.find("%s"); at != std::string::npos) out.replace(at, 2, arg);
  return out;
}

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

App::App(Options options) : opt_(std::move(options)) {}

App::~App() {
  // Everything made from SDL goes before the renderer, and the renderer before SDL itself.
  art_job_.cancel();
  if (save_job_.valid()) save_job_.wait();  // a state being written is finished
  st_.reset();
  ui_.reset();
  machine_.reset();
  for (SDL_Texture *&t : slot_tex_)
    if (t) SDL_DestroyTexture(t), t = nullptr;
  if (replay_tex_) SDL_DestroyTexture(replay_tex_);
  input_.close();
  audio_.close();
  text_.release();
  art_.release();
  cards_.release();
  screen_.release();
  if (preview_) SDL_DestroyTexture(preview_);
  if (preview_half_) SDL_DestroyTexture(preview_half_);
  if (game_tex_) SDL_DestroyTexture(game_tex_);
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

void App::show_message(std::function<Message()> make) {
  message_make_ = std::move(make);
  message_ = message_make_();
  mode_ = Mode::kMessage;
  if (!selftest_mode()) SDL_ShowCursor();
  poke();
}

void App::show_no_set() {
  show_message([this] { return no_rom_set_message(game_marks()); });
}

std::vector<RomMark> App::game_marks() const {
  std::vector<RomMark> out;
  for (const GameDesc &g : games()) {
    const auto known = set_marks_.find(g.id);
    const auto kept = settings_.rom_set.find(g.id);
    out.push_back(known != set_marks_.end()                              ? known->second
                  : kept != settings_.rom_set.end() && !kept->second.empty() ? RomMark::kUnread
                                                                             : RomMark::kMissing);
  }
  return out;
}

std::string App::shown_path(const std::filesystem::path &path) {
  std::error_code ec;
  std::filesystem::path full = std::filesystem::absolute(path, ec);
  if (ec) full = path;
  return path_to_utf8(full.lexically_normal().make_preferred());
}

RomSetResult App::read_shown(const std::filesystem::path &path, const GameDesc *want) {
  const std::string shown = shown_path(path);
  auto show = [&](const GameDesc *game, const RomMarks &files, const std::string &inner) {
    show_message([this, shown, game, files, inner] { return reading_message(shown, game, files, game_marks(), inner); });
    render();
    present();
  };
  show(want, {}, {});
  RomSetResult r = read_rom_set(path, want, [&](const GameDesc &g, const RomMarks &files, const std::string &inner) {
    show(&g, files, inner);
  });
  // How the game's set stands is changed by a good set and by its own: a stray file or a wrong set offered leaves the
  // game with the set it has, or with none.
  if (r.game) {
    const auto kept = settings_.rom_set.find(r.game->id);
    if (r.problems.empty())
      set_marks_[r.game->id] = RomMark::kOk;
    else if (kept != settings_.rom_set.end() && kept->second == shown)
      set_marks_[r.game->id] = RomMark::kBad;
  }
  return r;
}

bool App::open_rom_set(const std::filesystem::path &path, const GameDesc *want) {
  const std::string shown = shown_path(path);
  RomSetResult r = read_shown(path, want);
  if (!r.problems.empty()) {
    std::string said = describe(r.problems);
    if (!said.empty() && said.back() == '\n') said.pop_back();
    warn("the ROM set " + shown + (r.inner.empty() ? "" : " (read as the zip inside it, " + r.inner + ")") +
         " cannot be played:\n" + said);
    const std::vector<RomProblem> problems = r.problems;
    const GameDesc *game = r.game;
    const std::string inner = r.inner;
    show_message([this, shown, problems, game, inner] {
      return bad_rom_set_message(shown, problems, game, game_marks(), inner);
    });
    return false;
  }
  start_game(std::move(r), shown, true);
  return true;
}

void App::stop_game() {
  // A replay's board keeps its scores to itself (the player's own are on disk already).
  if (machine_ && !player_) shutdown_game();
  player_.reset();
  replay_done_ = false;
  art_job_.cancel();
  machine_.reset();
  art_.release();
  screen_.set_art(nullptr);
  game_ = nullptr;
  set_shown_.clear();
  saved_eeprom_.reset();
  restart_ = {};
  hud_ = HudText{};
}

void App::start_game(RomSetResult r, const std::string &shown, bool menu) {
  if (machine_ || game_) stop_game();
  game_ = r.game;
  set_shown_ = shown;
  set_inner_[game_->id] = r.inner;
  refused_sets_.erase(game_->id);
  set_marks_[game_->id] = RomMark::kOk;
  apply_game_sound();
  cards_.release();  // the game that ran before may have cut its art: its card reads it again
  // Where the set is, for the next start without --game and for the game data panel.
  // And that it is the game played last: the next start without a game named has it behind the game select.
  if (settings_.rom_set[game_->id] != shown || settings_.last_game != game_->id) {
    settings_.rom_set[game_->id] = shown;
    settings_.last_game = game_->id;
    save_settings_now();
  }
  // Its card is the one selected on the game select under its menus.
  ui_->set_selection(Page::kGameSelect, static_cast<int>(game_ - games().data()));
  if (std::string e = make_game_dirs(opt_.data, game_->id); !e.empty()) warn(e);
  // The machine runs the game the set is from (runner/game.h: its file names and idle-loop speedup).
  const ibara::Game *machine_game = ibara::find_game(game_->mame_set);
  ibara::Roms roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                             std::move(r.files.data[2]), r.files.data[3],
                                             machine_game ? *machine_game : ibara::game_ibara());
  r = RomSetResult{};
  // The menus' art, from a copy of the machine on a worker thread (or the cache it left last time).
  art_.release();
  screen_.set_art(nullptr);
  art_job_.start(*game_, roms, game_dir(opt_.data, game_->id) / "cache");
  start_machine(std::move(roms));
  runlog::stage("game", "game started: " + std::string(game_->title_en) + " (MAME " + game_->mame_set + ") from " +
                            runlog::scrub(shown));
  mode_ = Mode::kMenu;
  if (menu) ui_->open(settings_.first_run_done ? Page::kTitle : Page::kWelcome);
  if (!selftest_mode()) SDL_ShowCursor();
  poke();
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
  // The CPU's timing as Settings say at power-on: a credit keeps the timing its board started with.
  machine_->set_cpu_timing(wanted_timing());
  apply_cpu_engine();
  gadgets_.reset(game_id(), opt_.data);
  ach_.board(game_id());
  saved_eeprom_ = startup_eeprom();
  if (saved_eeprom_) machine_->set_eeprom(*saved_eeprom_);
  eeprom_from_state_ = false;
  if (st_) st_->eeprom_at_start = saved_eeprom_;
  // A fresh credit's recording, from power-on: plain until a state is loaded or the speed is changed.
  rec_.begin(game_id(), clock, machine_->eeprom());
  rec_.cpu_timing = machine_->cpu_timing();
  slow_ = stepping_ = false;
  steps_ = 0;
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

void App::apply_cpu_engine() {
  const CpuEngineUse before = engine_use_;
  if (!settings_.cpu_engine_auto)
    engine_use_ = CpuEngineUse::kInterpreterChosen;
  else
    engine_use_ = ibara::recomp::use_recompiler(*machine_) ? CpuEngineUse::kRecompiler
                                                            : CpuEngineUse::kInterpreterNoMemory;
  if (engine_use_ == before) return;
  runlog::line(engine_use_ == CpuEngineUse::kRecompiler        ? "cpu: the recompiler"
               : engine_use_ == CpuEngineUse::kInterpreterChosen ? "cpu: the interpreter (settings.toml asks for it)"
                                                                 : "cpu: the interpreter (this system gives no "
                                                                   "executable memory for the recompiler)");
}

void App::restart_machine() {
  if (!machine_) return;
  finish_credit();
  save_eeprom_now();
  ibara::Roms roms = machine_->roms();
  machine_.reset();
  start_machine(std::move(roms));
}

void App::save_eeprom_now() {
  if (!machine_ || player_) return;  // a replay's board keeps its scores to itself
  // After a state load the board holds the EEPROM the state was saved with, perhaps weeks old: writing it would undo
  // every score and operator setting kept since. The casual credit keeps its scores to itself until the next power-on.
  if (eeprom_from_state_) return;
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
  collect_save_job(true);
  finish_credit();
  save_eeprom_now();
  if (st_) st_->saved_at_exit = saved_eeprom_;
}

void App::pause() {
  mode_ = Mode::kMenu;
  // The stage and the score the game shows, for the pause menu (read once: the board is stopped under it).
  hud_ = machine_ ? find_hud(machine_->work_ram()) : HudText{};
  if (!player_) {
    if (rec_.credit && !hud_.stage.empty()) rec_.stage = hud_.stage;  // the credit's replay keeps the last one read
    refresh_slots();
  }
  ui_->open(Page::kPause);
  input_.release_keys();
  SDL_ShowCursor();
}

bool App::screenshot_key(const SDL_Event &e) const { return input_.presses(e, Sys::kScreenshot); }

void App::show_note(const std::string &text) {
  note_ = text;
  note_ns_ = SDL_GetTicksNS();
  poke();
}

void App::pad_event(const SDL_Event &e) {
  // Pads coming and going while the program runs: a note says which player's pad it is; a player's pad pulled out
  // in play pauses the game, so the player is not left without one.
  if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
    const int player = input_.player_of_pad(e.gdevice.which);
    runlog::line("pad unplugged" + (player >= 0 ? ": player " + std::to_string(player + 1) + "'s" : std::string()));
    input_.handle(e);
    if (player < 0) return;
    const std::string who = std::to_string(player + 1);
    if (mode_ == Mode::kGame) {
      pause();
      show_note(fmt_one(tr(S::kPadLostPaused), who));
    } else {
      show_note(fmt_one(tr(S::kPadLost), who));
    }
    audio_.ui(UiSound::kBack);
    return;
  }
  input_.handle(e);
  const int player = input_.player_of_pad(e.gdevice.which);
  const char *name = SDL_GetGamepadNameForID(e.gdevice.which);
  const std::string shown = name && *name ? name : tr(S::kGamepad);
  runlog::line("pad plugged in: " + std::string(name && *name ? name : "a pad with no name") +
               (player >= 0 ? ", player " + std::to_string(player + 1) + "'s" : std::string(", no player's")));
  if (player >= 0)
    show_note(fmt_one(fmt_one(tr(S::kPadJoined), std::to_string(player + 1)).c_str(), shown));
  else if (input_.waiting_pads() > 0)
    show_note(fmt_one(tr(S::kPadExtra), shown));
}

void App::menu_event(const SDL_Event &e) {
  if (ui_->capturing()) {
    // The menu waits for a key or a pad input to bind: Esc, a pad's Guide button or a click lets it be (and B, on
    // the Display page's screenshot row, where it cannot be bound).
    bool pad = false;
    const std::string name = input_.pressed_name(e, pad);
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || (!pad && name == "Escape") || (pad && name == "guide") ||
        (pad && name == "b" && ui_->capture_strict()))
      ui_->cancel_capture();
    else if (!name.empty())
      ui_->capture_input(name, pad);
    dir_latched_ = true;  // poll_pad_directions: what ended the wait moves nothing while held
    return;
  }
  if (ui_->page() == Page::kPause && machine_ && !replay_done_) {
    // While paused, frame advance runs the board one frame and keeps it stopped; slow motion lets it go on at half
    // its rate.
    const bool step = input_.presses(e, Sys::kFrameAdvance), slow = input_.presses(e, Sys::kSlowMotion);
    if (step || slow) {
      mode_ = Mode::kGame;
      audio_.set_game_level(1);
      input_.release_keys();
      if (fullscreen_) SDL_HideCursor();
      stepping_ = step;
      steps_ = step ? 1 : 0;
      slow_ = slow;
      if (!player_) rec_.casual = true;
      last_tick_ns_ = SDL_GetTicksNS();
      frame_credit_ = 0;
      queued_avg_ = queue_target_;
      audio_.ui(UiSound::kMove, 0.8f);
      return;
    }
  }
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
          n = (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) && (e.key.mod & SDL_KMOD_SHIFT) ? Nav::kAdd
                                                                                                       : Nav::kConfirm;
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
        case SDL_GAMEPAD_BUTTON_WEST: n = Nav::kAdd; break;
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
  // A direction bound on the Controls page is still held when the binding ends: it moves nothing until let go.
  if (ui_->capturing()) dir_latched_ = true;
  if (dir_latched_) {
    if (dir < 0 && !ui_->capturing()) dir_latched_ = false;
    held_dir_ = dir;
    return;
  }
  if (dir != held_dir_) {
    held_dir_ = dir;
    held_next_ = now + 0.38f;
    if (dir >= 0) {
      ui_->nav(n[dir], Device::kPad);
      poke();
    }
  } else if (dir >= 0 && now >= held_next_) {
    // A held direction's repeat comes with no event: it is drawn as a press is.
    held_next_ = now + 0.075f;
    ui_->nav(n[dir], Device::kPad);
    poke();
  }
}

bool App::pump_events() {
  SDL_Event e;
  bool any = false;
  // Before the events are read (reading them is when the system's list of screens changes): the screen the window is
  // on, so a screen pulled out from under it is known even with Automatic.
  shown_on_ = window_display();
  while (SDL_PollEvent(&e)) {
    any = true;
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
          // On the screen it is kept to, either way (apply_window). The self-test's hidden window goes by what it
          // was asked to be.
          const bool full = selftest_mode() ? window_applied_ > static_cast<int>(WindowMode::kWindowed) : fullscreen_;
          settings_.window = full ? WindowMode::kWindowed : last_full_;
          apply_window(e.key.scancode == SDL_SCANCODE_F11 ? "F11" : "Alt+Enter");
          save_settings_now();
          break;
        }
        if (e.type >= SDL_EVENT_DISPLAY_FIRST && e.type <= SDL_EVENT_DISPLAY_LAST) {
          // A screen came, went or changed: looked at once every event of this loop is read.
          screens_dirty_ = true;
          if (e.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED || e.type == SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED ||
              e.type == SDL_EVENT_DISPLAY_MOVED)
            screen_resized_ = e.display.displayID;
          break;
        }
        if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) {
          pad_event(e);
          break;
        }
        // Keys and pads always reach the input (a key let go in a menu is let go in the game), after what reads
        // what the event newly presses.
        const bool key_down = e.type == SDL_EVENT_KEY_DOWN;
        if (mode_ == Mode::kGame) {
          // The screenshot, and the pause menu: its binding, and always Esc and a pad's Guide button.
          const bool shot = screenshot_key(e);
          const bool menu = (key_down && e.key.scancode == SDL_SCANCODE_ESCAPE && !e.key.repeat) ||
                            (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) ||
                            input_.presses(e, Sys::kPause);
          const bool slow = input_.presses(e, Sys::kSlowMotion), step = input_.presses(e, Sys::kFrameAdvance);
          if (!key_down || !(shot || menu || slow || step)) input_.handle(e);  // a key that does these is not the game's
          if (shot)
            shot_wanted_ = true;
          else if (menu)
            pause();
          else if (slow || step)
            play_speed_key(slow ? Sys::kSlowMotion : Sys::kFrameAdvance);
          break;
        }
        if (mode_ == Mode::kMenu) menu_event(e);
        if (!key_down) input_.handle(e);
        if (mode_ == Mode::kMessage && key_down && !e.key.repeat) {
          if (e.key.scancode == SDL_SCANCODE_ESCAPE) quit_ = true;
          if (e.key.scancode == SDL_SCANCODE_TAB) {
            settings_.language = next_language();
            apply_settings(false);
            save_settings_now();
          }
          // Enter: the system's picker for the set's zip; F: for a folder holding its files.
          if ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) && !pick_)
            pick(PickFor::kRomZip, -1);
          if (e.key.scancode == SDL_SCANCODE_F && !pick_) pick(PickFor::kRomFolder, -1);
        }
        if (mode_ == Mode::kMessage && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && !pick_) {
          // A pad: A or Start for the zip, Y for a folder (as the game data panel's Alt).
          if (e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || e.gbutton.button == SDL_GAMEPAD_BUTTON_START)
            pick(PickFor::kRomZip, -1);
          if (e.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH) pick(PickFor::kRomFolder, -1);
        }
        break;
      }
    }
  }
  if (screens_dirty_) {
    screens_dirty_ = false;
    screens_changed();
    any = true;
  }
  if (mode_ == Mode::kMenu) poll_pad_directions();
  // Player 1's pad Start held for a second opens the pause menu, for a stick with no Guide button.
  if (input_.start_held(ui_now(), mode_ == Mode::kGame)) {
    pause();
    any = true;
  }
  return any;
}

int App::frames_due() {
  const bool slow = slow_ && !fast_ && mode_ == Mode::kGame;
  if (selftest_mode() && !real_timing_) {
    // As fast as it goes, nobody watching: one frame a loop, three fast-forwarded (or as many as a start that looks at
    // no picture asks), one every other in slow motion.
    if (slow) return (slow_phase_ = !slow_phase_) ? 1 : 0;
    if (fast_ && st_ && st_->fast_frames > 0) return st_->fast_frames;
    return fast_ ? kFastForward : 1;
  }
  const uint64_t now = SDL_GetTicksNS();
  double dt = static_cast<double>(now - last_tick_ns_) / 1e9;
  last_tick_ns_ = now;
  if (dt > 0.25) dt = 1.0 / kFrameRate;  // after a stall (a dragged window), carry on rather than catch up
  double rate = kFrameRate;
  if (slow) {
    // Half the board's rate; each sample is played twice (run_frame), so the sound keeps its pace an octave down.
    frame_credit_ += dt * rate * 0.5;
    const int n = std::min(static_cast<int>(frame_credit_), 2);
    frame_credit_ -= static_cast<int>(frame_credit_);
    return n;
  }
  if (fast_) {
    // Fast-forward: three frames for each of the board's, without sound (run_frame).
    frame_credit_ += dt * rate * kFastForward;
    const int n = std::min(static_cast<int>(frame_credit_), 4 * kFastForward);
    frame_credit_ -= static_cast<int>(frame_credit_);
    return n;
  }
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
  if (player_) {
    player_->apply(*machine_);  // a replay: the inputs it recorded, not the player's
  } else {
    // The self-tests' presses, by the frame; nothing outside them.
    if (st_) ach_inputs(), versus_inputs(), games_gadget_inputs(), games_ach_inputs(), session_inputs(), drop_inputs();
    input_.apply(*machine_, live);
    rec_.note(*machine_);  // what the board is given, frame by frame, for the credit's replay
  }
  machine_->run_frame();
  const bool plain = !player_ && !rec_.casual;
  gadgets_.after_frame(*machine_, SDL_GetTicksNS(), plain);  // they read; they change nothing
  if (const std::string e = gadgets_.take_problem(); !e.empty()) warn(e);
  if (st_) versus_after_frame(), games_gadget_after_frame(), games_ach_after_frame(), drop_after_frame();
  ach_.after_frame(*machine_, plain);  // reads too; reports a plain credit's
  sound_.clear();
  machine_->take_sound(sound_);
  const bool slow = slow_ && !fast_ && live;
  if (fast_ || (stepping_ && live)) {
    audio_.clear();  // fast-forward and frame advance are silent
  } else if (slow) {
    std::vector<int16_t> twice(sound_.size() * 2);
    for (size_t i = 0; i < sound_.size(); ++i) twice[2 * i] = twice[2 * i + 1] = sound_[i];
    if (!audio_.push(twice) && st_) st_->push_failed = true;
  } else if (!audio_.push(sound_) && st_) {
    st_->push_failed = true;
  }
  if (selftest_mode() && audio_.queued() > 16000) audio_.clear();  // the dummy device plays in real time
  if (++frames_since_save_check_ >= 300) {  // the scores, a few seconds after the game writes them
    frames_since_save_check_ = 0;
    save_eeprom_now();
  }
  if (player_ && machine_->frame() >= player_->frames()) end_replay();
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
  // Called with the window as the render target. The self-test pictures what a 1920 x 1080 display shows (or the
  // upright display its start sets).
  int w = test_canvas_.x, h = test_canvas_.y;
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
  if (game_)
    if (const auto it = set_inner_.find(game_->id); it != set_inner_.end()) s.set_inner = it->second;
  if (game_) {
    const auto given = opt_.roms.find(game_->id);
    s.set_given = (given != opt_.roms.end() && shown_path(given->second) == set_shown_) ||
                  (opt_.game && shown_path(*opt_.game) == set_shown_);
  }
  s.machine_running = machine_ != nullptr;
  s.cpu_engine = machine_ ? engine_use_ : CpuEngineUse::kNone;
  s.machine_frame = machine_ ? machine_->frame() : 0;
  s.game_tex = game_tex_;
  s.game_drawn = game_drawn_;
  s.game_rect = game_rect_;
  s.footprint = layout_.footprint;
  s.screen_preview = ui_->wants_screen_preview() ? preview_half_ : nullptr;
  s.screen_full = ui_->wants_screen_preview() ? preview_ : nullptr;
  s.screen_w = canvas_w_;
  s.screen_h = canvas_h_;
  s.screens = screens_;
  s.screen_ask_left = keep_.on ? std::max(0.0f, keep_.until - ui_now()) : -1.0f;
  s.art_progress = art_job_.running() ? art_job_.progress() : -1.0f;
  s.restart_progress = restart_.on && machine_ ? static_cast<float>(machine_->frame()) /
                                                     static_cast<float>(std::max<uint64_t>(1, restart_.show_at))
                                               : 0.0f;
  s.pad_name = input_.pad_name();
  for (int p = 0; p < 2; ++p) {
    s.pads[static_cast<size_t>(p)] = input_.pad(p) ? input_.pad_name(p) : std::string();
    if (input_.pad(p) && s.pads[static_cast<size_t>(p)].empty()) s.pads[static_cast<size_t>(p)] = tr(S::kGamepad);
    s.pad_types[static_cast<size_t>(p)] = input_.pad_type(p);
  }
  s.pads_waiting = input_.waiting_pads();
  s.stage = hud_.stage;
  s.score = hud_.found ? hud_.score1 : -1;
  s.top = hud_.found ? hud_.top : -1;
  s.data_dir = path_to_utf8(opt_.data);
  s.card_art = cards_.textures(renderer_, opt_.data, machine_ ? game_ : nullptr, settings_.rom_set);
  if (ui_->page() == Page::kRecords) s.records = ach_.view(game_id());
  // Save states and replays.
  if (mode_ == Mode::kMenu) {
    s.slots.resize(kStateSlots);
    for (int i = 0; i < kStateSlots; ++i) {
      const StateHead &h = slot_heads_[static_cast<size_t>(i)];
      SlotView &v = s.slots[static_cast<size_t>(i)];
      v.used = h.used;
      v.saved = shown_time(h.saved);
      v.saved_date = shown_date(h.saved);
      v.saved_clock = shown_clock(h.saved);
      v.stage = h.stage;
      v.score = h.score;
      v.casual = h.casual;
      v.problem = h.problem;
      v.picture = h.used ? slot_tex_[static_cast<size_t>(i)] : nullptr;
    }
    s.replays.reserve(replays_.size());
    for (const ReplayEntry &e : replays_) {
      ReplayView v;
      v.recorded = shown_time(e.head.recorded);
      v.recorded_date = shown_date(e.head.recorded);
      v.recorded_clock = shown_clock(e.head.recorded);
      v.length = shown_length(e.head.seconds());
      v.stage = e.head.stage;
      v.score = e.head.score;
      v.frames = e.head.frames;
      v.casual = e.head.casual;
      v.problem = e.problem;
      s.replays.push_back(std::move(v));
    }
    s.replay_picture = replay_tex_for_ >= 0 ? replay_tex_ : nullptr;
  }
  s.saving = save_job_.valid();
  s.casual = rec_.casual && !player_;
  s.replay = player_.has_value();
  s.replay_exact = replay_exact_;
  if (player_) {
    s.replay_when = shown_time(playing_.recorded);
    s.replay_progress = machine_ ? std::clamp(static_cast<float>(machine_->frame()) /
                                                  static_cast<float>(std::max<uint64_t>(1, player_->frames())),
                                              0.0f, 1.0f)
                                 : 0.0f;
  }
  s.slow = slow_;
  s.stepping = stepping_;
  s.fast = fast_;
  auto first_key = [&](Sys k) {
    const Binding &b = settings_.controls.bind[static_cast<size_t>(bind_index(k))];
    return b.keys.empty() ? std::string() : key_label(b.keys.front());
  };
  s.step_key = first_key(Sys::kFrameAdvance);
  s.fast_key = first_key(Sys::kFastForward);
  if (mode_ == Mode::kMenu && (ui_->page() == Page::kGameData || ui_->page() == Page::kGameSelect))
    s.data = game_data_view();
  s.refused_sets.resize(games().size());
  for (size_t i = 0; i < games().size(); ++i)
    if (const auto it = refused_sets_.find(games()[i].id); it != refused_sets_.end())
      s.refused_sets[i] = path_to_utf8(path_from_utf8(shown_path(it->second.path)).filename());
  if (offered_) s.update = {offered_->version, program_version(), offered_->file};
  s.updates_by_launcher = launcher_;
  s.update_checking = update_manual_ && update_.running();
  return s;
}

// Upright, the sisters' silhouettes stand in the band below only while no gadget does.
static void place_band_figures(GameScreen &screen, const Gadgets &gadgets, const Settings &s, int w, int h) {
  const ScreenLayout l = layout_screen(s, w, h);
  if (!l.bands) return;
  bool below = false;
  for (const SDL_FRect &b : gadgets.plan(s, w, h).boxes()) below = below || (b.w > 0 && b.y >= l.band[1].y);
  screen.set_band_figures(!below);
}

void App::make_screen_preview() {
  auto make = [&](SDL_Texture *&tex, int w, int h) {
    float tw = 0, th = 0;
    if (tex && SDL_GetTextureSize(tex, &tw, &th) && static_cast<int>(tw) == w && static_cast<int>(th) == h) return tex;
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    return tex;
  };
  if (!make(preview_, canvas_w_, canvas_h_) || !make(preview_half_, canvas_w_ / 2, canvas_h_ / 2)) return;
  SDL_SetRenderTarget(renderer_, preview_);
  place_band_figures(screen_, gadgets_, settings_, canvas_w_, canvas_h_);
  screen_.draw(renderer_, game_tex_, settings_, canvas_w_, canvas_h_);
  {
    const InkLog::Mute picture(ink_log());  // their words are part of the picture here, not the page's
    gadgets_.draw(renderer_, text_, art_, settings_, canvas_w_, canvas_h_, SDL_GetTicksNS());
  }
  // Halved exactly (each pixel the mean of four), so the filter's lines average out rather than shimmer when the
  // menu draws it smaller still.
  SDL_SetRenderTarget(renderer_, preview_half_);
  SDL_SetTextureScaleMode(preview_, SDL_SCALEMODE_LINEAR);
  SDL_SetTextureBlendMode(preview_, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(renderer_, preview_, nullptr, nullptr);
  SDL_SetTextureScaleMode(preview_, SDL_SCALEMODE_NEAREST);
  SDL_SetTextureScaleMode(preview_half_, SDL_SCALEMODE_LINEAR);
}

void App::render() {
  SDL_SetRenderTarget(renderer_, nullptr);
  if (!ensure_canvas()) return;
  // The menus, panels and screens in the colours of the game being shown (palette.h).
  use_palette(palette_of(game_));
  // Where the game goes: as the display settings say (screen.h), centred, turned by the rotation setting.
  layout_ = layout_screen(settings_, canvas_w_, canvas_h_);
  game_rect_ = layout_.view;
  if (mode_ == Mode::kGame) {
    SDL_SetRenderTarget(renderer_, canvas_);
    place_band_figures(screen_, gadgets_, settings_, canvas_w_, canvas_h_);
    screen_.draw(renderer_, game_tex_, settings_, canvas_w_, canvas_h_);
    // The gadgets beside the playfield, over the screen as shown (never into the board's own picture).
    gadgets_.draw(renderer_, text_, art_, settings_, canvas_w_, canvas_h_, SDL_GetTicksNS());
    // Small marks over play: a replay and how far it is, the play speed, a casual credit.
    if (player_ || fast_ || slow_ || stepping_ || rec_.casual) ui_->draw_play_marks(ui_state(), canvas_w_, canvas_h_, ui_now());
  } else if (mode_ == Mode::kMenu) {
    update_replay_picture();
    if (ui_->wants_screen_preview()) make_screen_preview();
    SDL_SetRenderTarget(renderer_, canvas_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    const UiState st = ui_state();
    ui_->draw(st, canvas_w_, canvas_h_, ui_now());
  } else {
    SDL_SetRenderTarget(renderer_, canvas_);
    message_fit_ = draw_message(renderer_, text_, canvas_w_, canvas_h_, message_, pick_ != nullptr);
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
  // A note (a screenshot taken, a pad come or gone) for a moment over the window, never in a picture taken: at the
  // foot of the screen in play, at the top right over the menus (whose keys are at the foot).
  const float age = static_cast<float>(static_cast<double>(SDL_GetTicksNS() - note_ns_) / 1e9);
  int w = 0, h = 0;
  SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
  if (!note_.empty() && age < 2.8f && mode_ == Mode::kMessage) {
    draw_board_note(renderer_, text_, w, h, message_, pick_ != nullptr, note_);  // before a ROM set: in that screen's own type
  } else if (!note_.empty() && age < 2.8f && text_.ok()) {
    using namespace palette;
    const bool play = mode_ == Mode::kGame;
    const MarksPlace place = marks_place(settings_, w, h);
    const float a = std::clamp(age / 0.12f, 0.0f, 1.0f) * std::clamp((2.8f - age) / 0.5f, 0.0f, 1.0f);
    if (play && place.bands) {
      // An upright screen in play: at the foot of the marks' strip above the game, clear of the game and the gadgets,
      // over as many lines as it needs.
      const float u = place.u, px = 22 * u, lh = std::round(30 * u);
      const std::vector<std::string> lines = text_.wrap(note_, Weight::kRegular, px, place.strip.w - 72 * u);
      float tw = 0;
      for (const std::string &l : lines) tw = std::max(tw, text_.width(l, Weight::kRegular, px));
      const float pw = std::round(std::min(place.strip.w, tw + 72 * u));
      const float ph = std::round(26 * u + lh * static_cast<float>(lines.size()));
      const SDL_FRect plate{std::round(place.strip.x + place.strip.w - pw), std::round(place.strip.y + place.strip.h - ph),
                            pw, ph};
      SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
      fill_rect(renderer_, plate, rgb(kDeepNavy, 0.9f * a));
      fill_rect(renderer_, {plate.x, plate.y, std::round(4 * u), plate.h}, rgb(kGold, a));
      float ly = plate.y + 13 * u + lh / 2 + 8 * u;
      for (const std::string &l : lines) {
        text_.draw(l, plate.x + 36 * u, ly, Weight::kRegular, px, rgb(kCream, a));
        ly += lh;
      }
      SDL_RenderPresent(renderer_);
      return;
    }
    // Over the menus on an upright screen, at the scale the menus have there.
    const float u = h > w ? std::min(static_cast<float>(w) / 1080.0f, static_cast<float>(h) / 1920.0f)
                          : static_cast<float>(h) / 1080.0f;
    const float px = 22 * u, tw = text_.width(note_, Weight::kRegular, px);
    const float pw = std::round(tw + 72 * u);
    const SDL_FRect plate{std::round(play ? 36 * u : static_cast<float>(w) - pw - 36 * u),
                          std::round(play ? static_cast<float>(h) - 92 * u : 36 * u), pw, std::round(56 * u)};
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    fill_rect(renderer_, plate, rgb(kDeepNavy, 0.9f * a));
    fill_rect(renderer_, {plate.x, plate.y, std::round(4 * u), plate.h}, rgb(kGold, a));
    text_.draw(note_, plate.x + 36 * u, plate.y + plate.h / 2 + 8 * u, Weight::kRegular, px, rgb(kCream, a));
  }
  SDL_RenderPresent(renderer_);
}

void App::take_screenshot() {
  if (!machine_ || !game_) return;
  const std::filesystem::path dir = game_dir(opt_.data, game_id()) / "screenshots";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  // Named by the local time it was taken; a second one in the same second gets a number.
  SDL_Time now = 0;
  SDL_DateTime t{};
  SDL_GetCurrentTime(&now);
  SDL_TimeToDateTime(now, &t, true);
  char stamp[64];
  std::snprintf(stamp, sizeof stamp, "%s-%04d%02d%02d-%02d%02d%02d", game_id().c_str(), t.year, t.month, t.day, t.hour,
                t.minute, t.second);
  std::string base = stamp;
  for (int n = 2; shot_names_.count(base) || std::filesystem::exists(dir / (base + ".png"), ec) ||
                  std::filesystem::exists(dir / (base + "-shown.png"), ec);
       ++n)
    base = std::string(stamp) + "-" + std::to_string(n);
  shot_names_.insert(base);
  // The board's own picture, upright, one pixel for each of its pixels.
  std::vector<uint8_t> native(upright_.size() * 3);
  for (size_t i = 0; i < upright_.size(); ++i) {
    native[i * 3 + 0] = static_cast<uint8_t>(upright_[i] >> 16);
    native[i * 3 + 1] = static_cast<uint8_t>(upright_[i] >> 8);
    native[i * 3 + 2] = static_cast<uint8_t>(upright_[i]);
  }
  // The screen as shown: the canvas render() just drew. Reading it back is all the loop waits for; the PNGs are
  // made and written on a worker thread (collect_screenshots says when).
  std::vector<uint8_t> shown;
  int w = 0, h = 0;
  const bool read = read_canvas(shown, w, h);
  if (st_) st_->shot_upright = upright_;
  shot_jobs_.push_back(std::async(std::launch::async, [dir, base, native = std::move(native),
                                                       shown = std::move(shown), w, h, read] {
    ShotDone d;
    d.dir = dir;
    d.base = base;
    const bool n = write_png(dir / (base + ".png"), native, kGameWidth, kGameHeight);
    const bool s = read && write_png(dir / (base + "-shown.png"), shown, w, h);
    if (n) d.native = dir / (base + ".png");
    if (s) d.shown = dir / (base + "-shown.png");
    d.ok = n && s;
    return d;
  }));
  // The board's time goes on from here: the moment spent reading the picture back is not caught up in a rush.
  last_tick_ns_ = SDL_GetTicksNS();
}

void App::collect_screenshots() {
  while (!shot_jobs_.empty() && shot_jobs_.front().wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const ShotDone d = shot_jobs_.front().get();
    shot_jobs_.pop_front();
    if (d.ok) {
      show_note(fmt_one(tr(S::kShotSaved), d.base + ".png"));
      audio_.ui(UiSound::kConfirm, 1.35f);
    } else {
      show_note(fmt_one(tr(S::kShotFailed), path_to_utf8(d.dir)));
      warn("cannot write a screenshot into " + path_to_utf8(d.dir));
    }
    if (st_) {
      st_->shot_native = d.native;
      st_->shot_shown = d.shown;
    }
  }
}

bool App::collect_art() {
  if (!art_job_.done() || art_.ok() || !game_) return false;
  ArtSet set = art_job_.take();
  if (!art_job_.problem().empty()) warn(art_job_.problem());
  if (set.pieces.empty()) return false;
  art_.make(renderer_, set, game_->art);
  art_.appeared_at = ui_now();
  // The side panels beside the game are composed from the same pictures.
  screen_.set_art(std::make_shared<const ArtSet>(set));
  if (st_) {
    st_->art_pieces = set.pieces.size();
    st_->art_from_cache = set.from_cache;
    st_->art_problem = art_job_.problem();
    st_->art_set = std::move(set);
  }
  return true;
}

bool App::handle_actions() {
  bool any = false;
  if (ui_->settings_changed) {
    ui_->settings_changed = false;
    apply_settings(false);
    save_settings_now();
    // CPU timing is a board's from power-on. A board with no credit begun (booting or waiting behind the menus)
    // starts again with the new one, so the next credit has it; a credit under way keeps its own.
    if (machine_ && !player_ && !rec_.credit && !restart_.on && machine_->cpu_timing() != wanted_timing())
      restart_machine();
    any = true;
  }
  while (!ui_->actions.empty()) {
    const Action a = ui_->actions.front();
    ui_->actions.pop_front();
    any = true;
    switch (a) {
      case Action::kOpenGameData:
      case Action::kCheckRomSet:
      case Action::kChooseRomSet:
      case Action::kChooseRomFolder:
      case Action::kOpenGameFolder:
      case Action::kForgetRomSet:
      case Action::kImportScores:
      case Action::kImportScoresFolder:
      case Action::kImportConfirm:
      case Action::kExportScores: game_data_action(a); break;
      case Action::kSwitchGame: switch_game(ui_->action_index); break;
      case Action::kCheckUpdatesNow:
        if (launcher_ || update_.running()) break;
        update_manual_ = true;
        if (selftest_mode()) {
          update_answer(std::nullopt, true);  // no network under the self-test: as offline
        } else {
          update_.start();
        }
        break;
      case Action::kOpenRelease:
        if (offered_ && !selftest_mode() && !SDL_OpenURL(offered_->url.c_str()))
          warn(std::string("cannot open the release page: ") + SDL_GetError());
        break;
      case Action::kSkipVersion:
        if (offered_) {
          settings_.skipped_version = offered_->version;
          save_settings_now();
          ui_->toast(format(tr(S::kUpdateSkipped), {offered_->version}));
        }
        break;
      case Action::kSaveState:
      case Action::kLoadState:
        if (a == Action::kSaveState)
          save_state(ui_->action_index);
        else if (!load_state(ui_->action_index))
          break;  // the slot stays open, the trouble said
        [[fallthrough]];
      case Action::kPlay:
      case Action::kResume:
        if (!machine_) break;
        stepping_ = false;  // a frame advance ends with the menu: the board goes on at its pace
        steps_ = 0;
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
      case Action::kDeleteState:
        if (!game_ || ui_->action_index < 0 || ui_->action_index >= kStateSlots) break;
        collect_save_job(true);
        delete_state(state_file(opt_.data, game_id(), ui_->action_index));
        ui_->toast(fmt_one(tr(S::kSlotDeleted), std::to_string(ui_->action_index + 1)));
        refresh_slots();
        break;
      case Action::kListReplays: refresh_replays(); break;
      case Action::kWatchReplay:
        if (ui_->action_index >= 0 && ui_->action_index < static_cast<int>(replays_.size()))
          watch_replay(replays_[static_cast<size_t>(ui_->action_index)].file);
        break;
      case Action::kDeleteReplay:
        if (ui_->action_index >= 0 && ui_->action_index < static_cast<int>(replays_.size())) {
          delete_replay(replays_[static_cast<size_t>(ui_->action_index)].file);
          ui_->toast(tr(S::kReplayDeleted));
          refresh_replays();
          ui_->set_selection(Page::kReplays, std::clamp(ui_->selection(Page::kReplays), 0,
                                                        std::max(0, static_cast<int>(replays_.size()) - 1)));
        }
        break;
      case Action::kRestartReplay:
        if (player_) {
          const std::filesystem::path file = playing_file_;
          watch_replay(file);  // if it cannot be read now, the replay shown goes on and the trouble is said
        }
        break;
      case Action::kStopReplay: stop_replay(); break;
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
      case Action::kSwapPads:
        // Each pad keeps the place it has now whenever it is plugged in again.
        input_.swap_players();
        settings_.controls.pad_guid = {input_.pad_guid(0), input_.pad_guid(1)};
        input_.set_controls(settings_.controls);
        save_settings_now();
        show_note(tr(S::kPadsSwapped));
        break;
      case Action::kFirstRunDone:
        settings_.first_run_done = true;
        save_settings_now();
        ui_->open(Page::kTitle);
        break;
      case Action::kKeepScreen: keep_screen(true); break;
      case Action::kRevertScreen: keep_screen(false); break;
    }
  }
  // A screen moved to and not answered for: back to the one before.
  if (keep_.on && ui_now() >= keep_.until) {
    keep_screen(false, true);
    any = true;
  }
  return any;
}

int App::run() {
  // The log is the first thing once the data folder is known (run_log.h): without it the program goes on.
  runlog::open(opt_.data);
  runlog::line("arguments: " + args_line(opt_.args));
  try {
    exit_code_ = run_loop();
  } catch (const std::exception &e) {
    // A line that ends the log: written even past the 1 MB at which ordinary lines stop.
    runlog::end_line(std::string("error: the program stops on an error: ") + e.what());
    exit_code_ = -1;
    throw;
  } catch (...) {
    runlog::end_line("error: the program stops on an error of an unknown kind");
    exit_code_ = -1;
    throw;
  }
  return exit_code_;
}

int App::run_loop() {
  start_ns_ = SDL_GetTicksNS();
  {
    std::error_code ec;
    std::filesystem::create_directories(opt_.data, ec);
    if (ec) warn("cannot make the data folder " + runlog::shown(opt_.data) + ": " + ec.message());
    std::string warning;
    settings_ = load_settings(opt_.data, warning);
    if (!warning.empty()) warn(warning);
    runlog::stage("settings", std::filesystem::exists(settings_path(opt_.data), ec)
                                  ? "settings read from " + runlog::shown(settings_path(opt_.data))
                                  : "settings: none kept yet, so the defaults");
    // Saves of the first versions, from before each game had a folder, belong to Ibara.
    std::string error;
    const std::string moved = carry_over_legacy_saves(opt_.data, default_game().id, error);
    if (!error.empty()) warn(error);
    if (!moved.empty()) warn(moved);
  }
  // How this run reports achievements: to the launcher (for the game it started), to the library's test log, or not.
  ach_.open(opt_.data, opt_.play.value_or(""));
  {
    // The program's words: lang/ beside it, and a lang/ in the data folder for a language a person adds there.
    const std::filesystem::path exe_dir = program_dir();
    if (selftest_mode()) fix_system_language("en");  // Auto means English in the self-test, on any computer
    if (std::string e = load_languages({exe_dir / "lang", opt_.data / "lang"}); !e.empty()) warn(e);
  }
  // The launcher keeps the program up to date itself. It sets RECOMPLAUNCHER=1 for every program it starts, and
  // RECOMPLAUNCHER_DATA for one with a manifest (its DEVELOPERS.md: never update yourself when RECOMPLAUNCHER=1).
  if (const char *env = SDL_getenv("RECOMPLAUNCHER"); env && std::string(env) == "1") launcher_ = true;
  if (const char *env = SDL_getenv("RECOMPLAUNCHER_DATA"); env && *env) launcher_ = true;
  runlog::line(launcher_ ? "started by RecompLauncher" + (opt_.play ? " for " + *opt_.play : std::string())
                         : std::string("not started by RecompLauncher"));
  if (selftest_mode())
    runlog::line("a self-test start (phase " + std::to_string(opt_.selftest_phase) + ")" +
                 (opt_.selftest_child.empty() ? "" : ", " + opt_.selftest_child));
  if (const std::string why = init_sdl(); !why.empty()) {
    // The self-test's starts share a log: a start that could not begin is said there, and fails the whole run.
    if (opt_.log && opt_.log->start_error.empty()) opt_.log->start_error = why;
    return 1;
  }
  apply_settings(true);
  // Is a newer release out? Asked once, on a thread of its own: starting does not wait, and offline nothing is said.
  if (settings_.check_updates && !launcher_ && !selftest_mode()) update_.start();

  if (selftest_mode()) selftest_begin();
  // The game the command line names, at its title menu; with none named, the game select (app_start.cpp).
  if (!open_named_game() && selftest_mode() && (opt_.selftest_phase <= 1 || opt_.selftest_phase == kArtSelftestPhase))
    return selftest_bad_set_exit();

  while (!quit_) {
    ++ui_frames_;
    ui_->set_time(ui_now());
    if (st_) selftest_tick();
    if (pump_events()) poke();
    if (quit_) break;
    if (collect_art()) poke();
    {
      // A ready card's art, cut while the game select is shown (card_art.h).
      const bool cards = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect;
      if (cards_.poll(opt_.data, machine_ ? game_ : nullptr, settings_.rom_set, cards) && cards) poke();
    }
    collect_save_job(false);  // a state written in the background: done, or its trouble said
    if (collect_pick() | collect_check() | collect_update()) poke();
    offer_update_if_calm();
    int ran = 0;
    if (machine_) {
      const bool live = mode_ == Mode::kGame;
      const bool frozen = mode_ == Mode::kMenu && ui_->covers_game() && !restart_.on;
      // Behind the menus the board boots to where it takes a coin and waits there for Play (a board left running
      // would keep a core busy for a picture nobody sees); it stops under the pause menu.
      const bool held = mode_ != Mode::kGame && !frozen && !legacy_loop_ && machine_->frame() >= boot_hold_frame();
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
      } else if (!frozen && !held && !replay_done_ && !(st_ && st_->hold_machine())) {
        const bool was_fast = fast_;
        fast_ = live && input_.held(Sys::kFastForward);
        if (was_fast && !fast_) {
          last_tick_ns_ = SDL_GetTicksNS();  // back to the board's rate from now, the sound queue refilling
          queued_avg_ = queue_target_;
        }
        if (stepping_ && live && !fast_) {
          // Frame advance: the board stands still but for a frame each press of the key.
          for (; steps_ > 0 && !replay_done_; --steps_, ++ran) run_frame(live);
          steps_ = 0;
          last_tick_ns_ = SDL_GetTicksNS();
        } else {
          // A self-test that wants a picture of the frame just run ends the loop's frames there.
          for (int n = frames_due(); n > 0 && !replay_done_ && !(st_ && st_->stop_loop); --n, ++ran) run_frame(live);
        }
      }
      if (ran) update_picture();
    }
    if (tell_session()) poke();
    const bool draw = wants_draw(ran);
    if (draw) {
      render();
      ++draws_;
      if (shot_wanted_) {
        shot_wanted_ = false;
        if (mode_ == Mode::kGame) take_screenshot();
      }
    }
    collect_screenshots();
    if (st_ && ran) selftest_after_frame(machine_->frame());
    if (draw) present();
    if (draw && !picture_logged_) {
      // The start's last stage: its first screen is up.
      picture_logged_ = true;
      runlog::stage("picture", "first picture shown: " +
                                   (mode_ == Mode::kMessage ? "the message \"" + message_.title + "\""
                                    : mode_ == Mode::kGame  ? std::string("the game")
                                    : machine_              ? std::string("the menus, the game behind them")
                                                            : std::string("the menus")));
    }
    if (handle_actions()) poke();
    if (quit_) break;
    if (!draw && idle_waits()) {
      wait_idle();  // nothing moves: sleep until input comes, or the next thing due
    } else if (legacy_loop_) {
      // The loop as it was, measured under --selftest (no vsync there): held to a 60 Hz display as vsync held it.
      const uint64_t period = 16'666'667, now = SDL_GetTicksNS();
      SDL_DelayNS(period - now % period);
    } else if (!selftest_mode() && ran == 0) {
      // Without vsync the loop would spin: rest a little when there was nothing to run.
      SDL_DelayNS(mode_ == Mode::kGame ? 1'000'000 : 4'000'000);
    }
  }
  shutdown_game();
  if (st_) selftest_finish();
  return 0;
}

}  // namespace rg
