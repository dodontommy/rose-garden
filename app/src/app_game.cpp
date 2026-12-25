// A game started and stopped (app.h): its ROM set read and shown, its board powered on and off, its EEPROM, the
// message screens, the pause, and its art arriving.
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
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

using namespace app_parts;

void App::show_message(std::function<Message()> make) {
  // Its keys as the pad's buttons while a pad is in use (made again when that changes: pump_events).
  message_make_ = [this, make = std::move(make)] {
    Message m = make();
    if (ui_ && ui_->pad_in_use()) use_pad_keys(m);
    return m;
  };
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
  if (game_) save_still();
  still_ = BulletStill{};
  still_tex_look_ = -1;
  paused_ahead_marks_.clear();
  paused_ahead_frame_ = ~uint64_t{0};
  practice_end();
  practice_retire();  // the game's practice: its workers stopped (a busy one let finish on its own)
  player_.reset();
  close_seek();
  bar_ = Bar{};
  replay_done_ = false;
  art_job_.cancel();
  museum_reset();
  ghost_job_.reset();  // a ghost being made of this game's replay: not for the next game
  ghost_work_ = GhostWork::kNone;
  ghost_track_.reset();
  ghost_source_.clear();
  clip_shadow_.stop();  // before its set goes
  shadow_pending_ = false;
  machine_.reset();
  clip_roms_.reset();  // a clip still waiting keeps its own hold on them
  clip_roms_game_ = nullptr;
  art_.release();
  screen_.set_art(nullptr);
  art_set_.reset();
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
  // The set as it was read, for the clips (app_clips.cpp): their board in the background and each clip's own copy are
  // made from it on worker threads, so a press in play never copies the set on the loop. Copied here, as the game is
  // loaded behind the menus (it is about 142 MB for Ibara).
  clip_roms_ = std::make_shared<const ibara::Roms>(roms);
  clip_roms_game_ = game_;
  // The menus' art, from a copy of the machine on a worker thread (or the cache it left last time).
  art_.release();
  screen_.set_art(nullptr);
  art_set_.reset();
  gadget_dirty_ = true;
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
  story_.attach(*machine_, game_id());
  marks_.attach(game_id());
  bullets_.attach(game_id());
  save_still();  // one taken on the board before (a credit restarted) is kept
  still_tex_look_ = -1;
  still_ = BulletStill{};  // the game's own still kept from a run before, if one is
  if (load_bullet_still(game_dir(opt_.data, game_id()) / "cache" / "bullet-still.bin", still_)) still_.frame = 0;
  still_unsaved_ = false;
  still_next_frame_ = 0;
  gadgets_.reset(game_id(), opt_.data);
  ach_.board(game_id());
  // The ghost Settings ask for, followed from power-on; and this credit's own track, made as it is played.
  ghost_rec_.reset(game_id(), true);
  ghost_rec_whole_ = true;
  refresh_ghost(false);
  restart_ghost();
  saved_eeprom_ = startup_eeprom();
  if (saved_eeprom_) machine_->set_eeprom(*saved_eeprom_);
  eeprom_from_state_ = false;
  if (st_) st_->eeprom_at_start = saved_eeprom_;
  // A fresh credit's recording, from power-on: plain until a state is loaded or the speed is changed.
  rec_.begin(game_id(), clock, machine_->eeprom());
  rec_.cpu_timing = machine_->cpu_timing();
  forget_clip_states();  // of the board before
  slow_ = stepping_ = false;
  steps_ = 0;
  frames_since_save_check_ = 0;
  std::fill(upright_.begin(), upright_.end(), 0u);
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
  game_drawn_ = false;
  ahead_shown_ = false;
  pacer_.reset();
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
  if (!rec_.practice.empty()) return;  // a practice credit (practice.h) earns no score: its table is not kept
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
  close_rank();  // a story being told is let go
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
  still_looked_ahead_ = false;  // the Enemy bullets row's picture is taken again from the picture paused on
  paused_ahead_marks_.clear();
  paused_ahead_frame_ = ~uint64_t{0};
  input_.release_keys();
  SDL_ShowCursor();
}

bool App::collect_art() {
  if (!art_job_.done() || art_.ok() || !game_) return false;
  ArtSet set = art_job_.take();
  if (!art_job_.problem().empty()) warn(art_job_.problem());
  if (set.pieces.empty()) return false;
  art_.make(renderer_, set, game_->art);
  art_.appeared_at = ui_now();
  // The side panels beside the game are composed from the same pictures.
  art_set_ = std::make_shared<const ArtSet>(set);
  screen_.set_art(art_set_);
  gadget_dirty_ = true;
  if (st_) {
    st_->art_pieces = set.pieces.size();
    st_->art_from_cache = set.from_cache;
    st_->art_problem = art_job_.problem();
    st_->art_set = std::move(set);
  }
  return true;
}

}  // namespace rg
