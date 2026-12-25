// Save states, replays and the play speed (docs/spec/app.md, "Player features"): the program's side of them. The
// machine saves and restores itself (ibara::Machine::save_state); the files are states.h's and replay.h's.
#include <algorithm>
#include <cstdio>

#include "app.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

void warn(const std::string &s) { runlog::warn(s); }

// `pattern` with its first %s replaced by `arg`.
std::string fmt_one(const std::string &pattern, const std::string &arg) {
  std::string out = pattern;
  if (const size_t at = out.find("%s"); at != std::string::npos) out.replace(at, 2, arg);
  return out;
}

bool same_time(const ibara::RtcTime &a, const ibara::RtcTime &b) {
  return a.year == b.year && a.month == b.month && a.day == b.day && a.day_of_week == b.day_of_week &&
         a.hour == b.hour && a.minute == b.minute && a.second == b.second;
}

}  // namespace

SDL_Texture *App::picture_texture(SDL_Texture *&tex, const std::vector<uint32_t> &upright) {
  if (upright.size() != static_cast<size_t>(kGameWidth) * kGameHeight) return nullptr;
  if (!tex) {
    tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, kGameWidth, kGameHeight);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
  }
  SDL_UpdateTexture(tex, nullptr, upright.data(), kGameWidth * 4);
  return tex;
}

// ---------------------------------------------------------------------------------------------------------------
// Play speed

void App::play_speed_key(Sys s) {
  // Slow motion toggles (and carries on from frame advance); frame advance stops the board, then runs a frame a
  // press. A credit played so is not a plain one; a replay watched so stays what it was.
  if (s == Sys::kSlowMotion) {
    if (stepping_) {
      stepping_ = false;
      slow_ = true;
    } else {
      slow_ = !slow_;
    }
  } else {
    if (!stepping_) {
      stepping_ = true;
      steps_ = 0;
    } else {
      ++steps_;
    }
  }
  if (!player_ && (slow_ || stepping_)) rec_.casual = true;
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  queued_avg_ = queue_target_;
  audio_.ui(UiSound::kMove, slow_ || stepping_ ? 0.8f : 1.2f);
}

// ---------------------------------------------------------------------------------------------------------------
// Save states

void App::set_slot_picture(int slot) {
  StateHead &h = slot_heads_[static_cast<size_t>(slot)];
  if (h.picture.empty()) {
    if (slot_tex_[static_cast<size_t>(slot)]) SDL_DestroyTexture(slot_tex_[static_cast<size_t>(slot)]);
    slot_tex_[static_cast<size_t>(slot)] = nullptr;
    return;
  }
  picture_texture(slot_tex_[static_cast<size_t>(slot)], h.picture);
}

void App::refresh_slots() {
  if (!game_) return;
  for (int i = 0; i < kStateSlots; ++i) {
    if (i == save_job_slot_ && save_job_.valid()) continue;  // being written: what was saved is shown already
    slot_heads_[static_cast<size_t>(i)] = read_state_head(state_file(opt_.data, game_id(), i));
    if (!slot_heads_[static_cast<size_t>(i)].problem.empty())
      warn("state slot " + std::to_string(i + 1) + ": " + slot_heads_[static_cast<size_t>(i)].problem);
    set_slot_picture(i);
  }
}

void App::collect_save_job(bool wait) {
  if (!save_job_.valid()) return;
  if (!wait && save_job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  const std::string err = save_job_.get();
  const int slot = save_job_slot_;
  save_job_slot_ = -1;
  if (!err.empty()) {
    warn("state slot " + std::to_string(slot + 1) + ": " + err);
    show_note(fmt_one(tr(S::kSlotWriteFailed), err));
    if (st_) st_->state_error = err;
    slot_heads_[static_cast<size_t>(slot)] = read_state_head(state_file(opt_.data, game_id(), slot));
    set_slot_picture(slot);
  }
}

void App::save_state(int slot) {
  if (!machine_ || !game_ || player_ || slot < 0 || slot >= kStateSlots) return;
  collect_save_job(true);
  StateHead h;
  h.used = true;
  h.game = game_id();
  h.saved = local_time_now();
  h.stage = hud_.stage;
  h.score = hud_.found ? hud_.score1 : -1;
  h.frame = machine_->frame();
  h.casual = rec_.casual;
  h.gadgets = gadgets_.mark();
  h.picture = upright_;
  std::vector<uint8_t> machine = machine_->save_state();
  std::string recording = replay_text(rec_, true);
  // Shown at once; the file is compressed and written on a worker thread while play goes on.
  slot_heads_[static_cast<size_t>(slot)] = h;
  set_slot_picture(slot);
  if (st_) st_->state_bytes = machine.size();
  save_job_ = std::async(std::launch::async, [file = state_file(opt_.data, game_id(), slot), h = std::move(h),
                                              recording = std::move(recording), machine = std::move(machine)] {
    return write_state(file, h, recording, machine);
  });
  save_job_slot_ = slot;
  show_note(fmt_one(tr(S::kSlotSaved), std::to_string(slot + 1)));
}

bool App::load_state(int slot) {
  if (!machine_ || !game_ || player_ || slot < 0 || slot >= kStateSlots) return false;
  collect_save_job(true);
  StateHead h;
  std::string recording;
  std::vector<uint8_t> state;
  const std::string name = std::to_string(slot + 1);
  auto fail = [&](const std::string &why) {
    warn("state slot " + name + " cannot be loaded: " + why);
    ui_->toast(fmt_one(fmt_one(tr(S::kSlotReadFailed), name), why));
    audio_.ui(UiSound::kLocked);
    if (st_) st_->state_error = why;
    return false;
  };
  if (std::string e = read_state(state_file(opt_.data, game_id(), slot), h, recording, state); !e.empty()) return fail(e);
  if (h.game != game_id()) return fail("it is from another game");
  Replay rec;
  if (std::string e = parse_replay(recording, rec); !e.empty()) return fail("its recording: " + e);
  // What the board holds now, kept before the state replaces it: the scores written so far (the state's EEPROM is
  // never written back: save_eeprom_now), and the credit played, as a replay of its own when the state is not from
  // its power-on (from another session or credit; a state from this one carries the credit on).
  save_eeprom_now();
  const bool same_power_on = rec.game == rec_.game && rec.eeprom == rec_.eeprom && same_time(rec.clock, rec_.clock);
  if (!same_power_on) finish_credit();
  try {
    machine_->load_state(state);
  } catch (const ibara::StateError &e) {
    return fail(e.what());
  }
  bullets_.forget();  // the bullets of the play before the load are not this board's
  paused_ahead_marks_.clear();
  paused_ahead_frame_ = ~uint64_t{0};
  // The credit goes on from the state: the states kept for clips were of what came after it, the state itself is not;
  // the board in the background starts from it.
  forget_clip_states();
  shadow_from_frame_ = machine_->frame();
  shadow_from_ = std::make_shared<const std::vector<uint8_t>>(std::move(state));
  eeprom_from_state_ = true;
  // The credit's recording goes on from the moment saved; it now holds a load, so it is casual.
  rec_ = std::move(rec);
  rec_.casual = true;
  // The board goes on with the timing the state's credit was made with (its recording says which; one without the line
  // was made under the interpreter's), whatever Settings say now, so the credit's replay plays back under one timing.
  // The machine state holds the cache timing model's own state, so the switch continues the run as it was made.
  machine_->set_cpu_timing(rec_.cpu_timing);
  story_.state_loaded();  // its story is no longer the recording's whole: not kept
  marks_.state_loaded();
  gadgets_.reset(game_id(), opt_.data, h.gadgets);
  ach_.forget();  // the credit from here is casual: it reports nothing, and is not one followed from its start
  ghost_rec_whole_ = false;  // no longer a recording from power-on: no track of it is kept
  restart_ghost();           // the ghost from the state's next stage
  stepping_ = false;
  ahead_shown_ = false;  // the state's own picture, not a run-ahead's from before it
  update_picture();
  hud_ = find_hud(machine_->work_ram());
  audio_.clear();
  input_.release_forced();
  frames_since_save_check_ = 0;
  show_note(fmt_one(tr(S::kSlotLoaded), name));
  return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Replays

void App::finish_credit() {
  if (!machine_ || !game_ || player_) return;
  if (!rec_.credit || rec_.frames == 0) return;  // the attract mode alone: nothing to keep
  gadgets_.leave_credit();  // left before its end: its score stands for the score pace
  if (const std::string e = gadgets_.take_problem(); !e.empty()) warn(e);
  Replay r = rec_;
  r.recorded = local_time_now();
  const HudText hud = find_hud(machine_->work_ram());
  if (!hud.stage.empty()) r.stage = hud.stage;  // else the last stage the pause menu read (pause)
  r.score = hud.found ? hud.score1 : -1;
  r.end_ram = machine_->ram_crc();
  r.end_picture = machine_->picture_crc();
  std::filesystem::path written;
  if (std::string e = save_replay(replays_dir(opt_.data, game_id()), r, upright_, written); !e.empty()) {
    warn("the replay could not be written: " + e);
    if (st_) st_->replay_error = e;
  } else {
    last_replay_ = written;
    // Its ghost's track beside it, made as it was played (a plain credit's): the next "my best run" is ready at once.
    keep_credit_ghost(written, r);
    // The rank story beside it, when it has followed the whole recording (a state loaded: it can be told again from
    // the replay, rank_story_of_replay).
    if (story_.known() && story_.whole()) {
      RankStory told = story_;
      told.finish();
      if (std::string e = save_rank_story(rank_story_file(written), told); !e.empty()) {
        warn("the rank story could not be written: " + e);
        if (st_) st_->replay_error = "rank story: " + e;
      }
    }
    // And the credit's marks the rank's story is drawn against (rank_view.h): its lives lost, bosses, game overs.
    if (marks_.known() && marks_.whole()) {
      if (std::string e = save_rank_marks(rank_marks_file(written), marks_); !e.empty()) {
        warn("the credit's marks could not be written: " + e);
        if (st_) st_->replay_error = "marks: " + e;
      }
    }
  }
  if (st_) selftest_keep_replay(r);  // beside the pictures: a replay of one system's is played on another's
  rec_.credit = false;
}

void App::refresh_replays() {
  replays_ = game_ ? list_replays(replays_dir(opt_.data, game_id())) : std::vector<ReplayEntry>{};
  // With them the runs kept from the replay board (their own folder: never the player's best run or records), each by
  // the time it was kept and the name its player gave.
  kept_runs_.clear();
  if (game_) {
    std::map<std::filesystem::path, std::string> names;
    for (const FetchedRun &f : list_fetched_runs(opt_.data, game_id()))
      names[f.file] = f.problem.empty() && !f.run.name.empty() ? f.run.name : std::string("?");
    for (ReplayEntry &e : list_replays(fetched_runs_dir(opt_.data, game_id()))) {
      const std::string stem = path_to_utf8(e.file.stem());
      if (e.head.recorded.empty() && stem.size() >= 19 && stem.compare(0, 4, "run-") == 0)
        e.head.recorded = stem.substr(4, 4) + "-" + stem.substr(8, 2) + "-" + stem.substr(10, 2) + "T" +
                          stem.substr(13, 2) + ":" + stem.substr(15, 2) + ":" + stem.substr(17, 2);
      const auto n = names.find(e.file);
      kept_runs_[e.file] = n != names.end() ? n->second : std::string("?");
      replays_.push_back(std::move(e));
    }
    std::stable_sort(replays_.begin(), replays_.end(), [](const ReplayEntry &a, const ReplayEntry &b) {
      return a.head.recorded > b.head.recorded;
    });
  }
  board_read_shared();
  replay_tex_for_ = -1;
  sel_marks_for_ = -1;
}

void App::update_replay_picture() {
  if (!ui_ || ui_->page() != Page::kReplays || replays_.empty()) return;
  const int sel = std::clamp(ui_->selection(Page::kReplays), 0, static_cast<int>(replays_.size()) - 1);
  if (sel == replay_tex_for_) return;
  replay_tex_for_ = sel;
  std::vector<uint32_t> picture;
  if (load_replay_picture(replays_[static_cast<size_t>(sel)].file, picture)) {
    picture_texture(replay_tex_, picture);
  } else if (replay_tex_) {
    SDL_DestroyTexture(replay_tex_);
    replay_tex_ = nullptr;
  }
}

bool App::watch_replay(const std::filesystem::path &file, uint64_t seek_to, uint64_t start) {
  if (!machine_ || !game_) return false;
  Replay r;
  if (std::string e = load_replay(file, r); !e.empty() || r.game != game_id()) {
    const std::string why = e.empty() ? "it is from another game" : e;
    warn("the replay " + path_to_utf8(file) + " cannot be played: " + why);
    ui_->toast(fmt_one(tr(S::kReplayReadFailed), why));
    audio_.ui(UiSound::kLocked);
    return false;
  }
  board_watching_ = false;  // a shared run watched says so after this (App::board_action)
  // The board the player had goes (its credit kept, if it was one); the replay gets a board of its own, powered on
  // from the replay's clock and EEPROM, and writes nothing back.
  collect_save_job(true);
  finish_credit();
  save_eeprom_now();
  ibara::Roms roms = machine_->roms();
  machine_.reset();
  machine_ = std::make_unique<ibara::Machine>(std::move(roms), r.clock);
  machine_->set_sound_recording(true);
  machine_->set_cpu_timing(r.cpu_timing);  // as it was recorded, whatever Settings say now
  apply_cpu_engine();  // either engine plays it alike
  story_.attach(*machine_, r.game);  // a replay's board tells its story too (never written)
  marks_.attach(r.game);
  gadgets_.reset(game_id(), opt_.data);
  ach_.board(game_id());  // a replay's board: watched, never reported
  ghost_rec_whole_ = false;  // a replay keeps the track it has
  refresh_ghost(false);
  restart_ghost();  // the ghost beside the replay too, from its power-on
  machine_->set_eeprom(r.eeprom);
  // Its seek: a worker plays it on a board of its own, so any place it has passed can be gone to at once.
  open_seek(r, file);
  player_.emplace(r);
  playing_full_ = r;  // for a clip of it
  forget_clip_states();
  playing_ = std::move(r);
  playing_.inputs.clear();
  playing_file_ = file;
  rec_ = Replay{};
  replay_done_ = replay_exact_ = false;
  slow_ = stepping_ = false;
  std::fill(upright_.begin(), upright_.end(), 0u);
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
  game_drawn_ = false;
  hud_ = HudText{};
  audio_.clear();
  input_.release_forced();
  test_frames_ = 0;
  restart_ = Restart{};
  mode_ = Mode::kGame;
  audio_.set_game_level(1);
  input_.release_keys();
  if (fullscreen_) SDL_HideCursor();
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  queued_avg_ = queue_target_;
  bar_ = Bar{};
  // A moment of it asked for: it runs on unseen to there first, behind the restart page, then plays.
  seek_ = Seek{seek_to > 0 && seek_to < player_->frames(), seek_to};
  if (seek_.on) {
    mode_ = Mode::kMenu;
    ui_->open(Page::kRestarting);
    SDL_ShowCursor();
  } else if (start > 0) {
    // A mark chosen on the replays page: gone to as soon as the seek has reached it (the bar says so meanwhile).
    bar_go(start, true);
  }
  return true;
}

void App::end_replay() {
  replay_done_ = true;
  replay_exact_ = machine_->ram_crc() == playing_.end_ram && machine_->picture_crc() == playing_.end_picture;
  if (st_) {
    st_->replay_end_frame = machine_->frame();
    st_->replay_end_ram = machine_->ram_crc();
    st_->replay_end_picture = machine_->picture_crc();
  }
  fast_ = slow_ = stepping_ = false;
  mode_ = Mode::kMenu;
  ui_->open(Page::kReplayEnd);
  input_.release_keys();
  SDL_ShowCursor();
  audio_.ui(UiSound::kConfirm, replay_exact_ ? 1.2f : 0.7f);
}

void App::stop_replay() {
  if (!player_ || !machine_) return;
  seek_ = Seek{};
  player_.reset();
  bar_ = Bar{};  // its seek stays while the replays page does (the loop closes it once that is left)
  replay_done_ = false;
  ibara::Roms roms = machine_->roms();
  machine_.reset();
  start_machine(std::move(roms));
  mode_ = Mode::kMenu;
  ui_->open(Page::kTitle);
  if (board_watching_) {
    // A shared run watched: back to it on the Shared runs page, as it was left (the list as it stood).
    board_watching_ = false;
    ui_->push(Page::kBoard);
    ui_->push(Page::kBoardRun);
  } else {
    ui_->push(Page::kReplays);
    refresh_replays();
  }
  SDL_ShowCursor();
}

}  // namespace rg
