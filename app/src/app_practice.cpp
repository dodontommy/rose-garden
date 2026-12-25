// Practice (docs/plans/m5, `practice-screen`): the program's side of the Practice page and of a practice credit in
// play. The engine is practice.h, used as it is; the page is ui_practice.cpp; what the program keeps is
// practice_state.h. docs/notes/findings.md, "The Practice screen", says why each thing is as it is.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "app.h"
#include "boss_watch.h"
#include "clip.h"
#include "hud.h"
#include "machine_engine.h"
#include "miniz.h"
#include "practice_state.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

void warn(const std::string &s) { runlog::warn(s); }

constexpr int kPictureAfterStage = 150;  // a stage's picture: this many frames after it began (its name is up)
constexpr int kPictureAfterBoss = 90;    // a boss's: after it came
constexpr uint64_t kBossMost = 40000;    // a stage run on this long with no boss: no picture of it
constexpr float kPromptSeconds = 4;      // the moment's choice to start again, after a life lost
constexpr int kKeptBossesMost = 3;       // boss starts kept in memory (some 40 MB each) before the keep is let go
constexpr int kUsualLives = 2, kUsualBombs = 0;  // what each game gives a credit's start (findings.md)

uint8_t ram8(const ibara::Machine &m, uint32_t a) {
  const std::vector<uint8_t> &ram = m.work_ram();
  const uint32_t at = a - ibara::Machine::kWorkRamBase;
  return at < ram.size() ? ram[at] : 0;
}

uint32_t ram32(const ibara::Machine &m, uint32_t a) {
  return static_cast<uint32_t>(ram8(m, a)) << 24 | static_cast<uint32_t>(ram8(m, a + 1)) << 16 |
         static_cast<uint32_t>(ram8(m, a + 2)) << 8 | ram8(m, a + 3);
}

void poke8(ibara::Machine &m, uint32_t a, uint8_t v) { apply_poke(m, ReplayPoke{m.frame() + 1, a, {v}}); }

// The pictures kept between runs: {data}/<game>/cache/practice-<entry>.bin, the upright picture deflated.
constexpr char kPictureMagic[4] = {'R', 'G', 'P', '1'};
constexpr int kPicW = App::kGameWidth, kPicH = App::kGameHeight;

std::filesystem::path picture_file(const std::filesystem::path &cache, int entry) {
  return cache / ("practice-" + std::to_string(entry) + ".bin");
}

bool read_picture(const std::filesystem::path &file, std::vector<uint32_t> &out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (body.size() < 8 || std::memcmp(body.data(), kPictureMagic, 4) != 0) return false;
  std::vector<uint8_t> px(static_cast<size_t>(kPicW) * kPicH * 4);
  mz_ulong len = static_cast<mz_ulong>(px.size());
  if (mz_uncompress(px.data(), &len, reinterpret_cast<const unsigned char *>(body.data() + 4),
                    static_cast<mz_ulong>(body.size() - 4)) != MZ_OK ||
      len != px.size())
    return false;
  out.resize(static_cast<size_t>(kPicW) * kPicH);
  for (size_t i = 0; i < out.size(); ++i)
    out[i] = static_cast<uint32_t>(px[4 * i]) << 16 | static_cast<uint32_t>(px[4 * i + 1]) << 8 | px[4 * i + 2];
  return true;
}

void write_picture(const std::filesystem::path &file, const std::vector<uint32_t> &pic) {
  std::vector<uint8_t> px(pic.size() * 4);
  for (size_t i = 0; i < pic.size(); ++i) {
    px[4 * i] = static_cast<uint8_t>(pic[i] >> 16);
    px[4 * i + 1] = static_cast<uint8_t>(pic[i] >> 8);
    px[4 * i + 2] = static_cast<uint8_t>(pic[i]);
  }
  mz_ulong len = mz_compressBound(static_cast<mz_ulong>(px.size()));
  std::vector<uint8_t> z(len);
  if (mz_compress2(z.data(), &len, px.data(), static_cast<mz_ulong>(px.size()), MZ_BEST_SPEED) != MZ_OK) return;
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out.write(kPictureMagic, 4);
  out.write(reinterpret_cast<const char *>(z.data()), static_cast<std::streamsize>(len));
}

// The pictures' worker: each stage's start (practice_start, the first one from power-on, the rest from the entry it
// keeps), then each boss, the stage run on from its start with nothing pressed and the ship kept from harm as practice
// keeps it on the way to a boss (practice.cpp), to the boss's coming. Asked to stop, it stops within a frame of a run
// on to a boss (a stage's start, a few seconds, runs to its end).
void make_pictures(std::shared_ptr<PracticePictures> sh, PracticeBoard board, std::string id, std::vector<int> want,
                   std::filesystem::path cache, bool low) {
  struct Done {
    PracticePictures &s;
    ~Done() { s.done = true; }
  } done{*sh};
  if (low) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  const PracticeGame *g = practice_game(id);
  const GadgetMemory *gm = gadget_memory(id);
  if (!g) return;
  PracticeKeep keep;
  auto go_on = [&] {
    while (sh->hold && !sh->stop) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    return !sh->stop;
  };
  auto put = [&](int entry, std::vector<uint32_t> pic) {
    if (!pic.empty()) write_picture(picture_file(cache, entry), pic);
    const std::lock_guard<std::mutex> l(sh->mutex);
    sh->made.push_back({entry, std::move(pic)});
  };
  // On with nothing pressed, the ship kept from harm (the game's own time without harm held up, a life lost given
  // back), `frames` frames or until `until` says so. False: asked to stop, or the stage ended.
  auto run_on = [&](ibara::Machine &m, uint64_t frames, const std::function<bool()> &until) {
    const int counter = ram8(m, g->counter), lives = ram8(m, g->player + g->lives);
    for (uint64_t i = 0; i < frames; ++i) {
      if (!go_on()) return false;
      if (ram8(m, g->player) == g->state_on && ram8(m, g->player + g->guard) < 16) poke8(m, g->player + g->guard, 240);
      m.run_frame();
      if (ram8(m, g->counter) != counter) return false;
      if (ram8(m, g->player + g->lives) < lives) poke8(m, g->player + g->lives, static_cast<uint8_t>(lives));
      if (until && until()) return true;
    }
    return true;
  };
  for (int pass = 0; pass < 2; ++pass)
    for (const int entry : want) {
      const bool boss = entry % 2 == 1;
      if (boss != (pass == 1)) continue;
      if (!go_on()) return;
      PracticeSetup s;
      s.stage = entry / 2 + 1;
      PracticeCredit c;
      if (const std::string e = practice_start(board, id, s, c, nullptr, &keep); !e.empty()) {
        warn("practice: no picture of " + std::string(boss ? "boss " : "stage ") + std::to_string(s.stage) + ": " + e);
        put(entry, {});
        continue;
      }
      ibara::Machine &m = *c.machine;
      bool ok = true;
      if (boss) {
        if (!gm) {
          put(entry, {});
          continue;
        }
        BossWatch w;
        bool came = false;
        ok = run_on(m, kBossMost, [&] {
          w.frame(read_enemies(m, gm), read_frame_counter(m, gm));
          return came = boss_here(w);
        });
        if (sh->stop) return;
        ok = ok && came && run_on(m, kPictureAfterBoss, {});
      } else {
        ok = run_on(m, kPictureAfterStage, {});
      }
      if (sh->stop) return;
      std::vector<uint32_t> pic;
      if (ok) upright_picture(m.screen(), pic);
      put(entry, std::move(pic));
    }
}

// A picture's sum (FNV-1a over its pixels), to tell two pictures apart.
uint64_t picture_sum(const std::vector<uint32_t> &pic) {
  uint64_t h = 1469598103934665603ull;
  for (const uint32_t p : pic) h = (h ^ (p & 0xFFFFFF)) * 1099511628211ull;
  return h;
}

// `r` cut after its frame `f`, as a recording made by playing it to there would be (practice_take_over): the presses
// let go by then, those still held, the writes, Casual and saying what it began as.
Replay cut_replay(const Replay &r, uint64_t f, const std::string &what) {
  Replay out;
  out.begin(r.game, r.clock, r.eeprom);
  out.cpu_timing = r.cpu_timing;
  std::vector<ReplayInput> kept;
  for (const ReplayInput &in : r.events()) {
    if (in.frame > f) continue;
    using B = ibara::Button;
    if (in.button == B::coin1 || in.button == B::coin2 || in.button == B::start1 || in.button == B::start2 ||
        in.button == B::service1)
      out.credit = true;
    if (in.frame + in.hold <= f)
      kept.push_back(in);
    else
      out.down_at[static_cast<size_t>(in.button)] = in.frame;
  }
  // In the order they were let go (Replay::note), then by button.
  std::stable_sort(kept.begin(), kept.end(), [](const ReplayInput &a, const ReplayInput &b) {
    return a.frame + a.hold != b.frame + b.hold ? a.frame + a.hold < b.frame + b.hold : a.button < b.button;
  });
  out.inputs = std::move(kept);
  out.frames = f;
  for (const ReplayPoke &p : r.pokes)
    if (p.frame <= f) out.pokes.push_back(p);
  out.practice = what;
  out.casual = true;
  return out;
}

// The preview board brought to `f`: the replay's state just before it, then that frame played, so its picture is the
// frame's own and playing on from it is the straight playback.
bool seek_preview(PracticeState &p, uint64_t f) {
  if (!p.seek || !p.preview || !p.preview_player || f == 0) return false;
  const ReplaySeek::Seek s = p.seek->seek(f - 1, *p.preview, *p.preview_player);
  jit_run_here();  // the seek loaded a state (and may have made the board's recompiler again)
  if (!s.ok) return false;
  p.preview_player->apply(*p.preview);
  p.preview->run_frame();
  jit_run_here();
  p.preview_at = f;
  return true;
}

std::string choice_file_text(const PracticeChoice &c) {
  char rank[16];
  std::snprintf(rank, sizeof rank, "%06X", static_cast<unsigned>(c.rank));
  std::ostringstream o;
  o << "# The Practice page's last choice for this game (RoseGarden.exe writes it).\n"
    << "tab=" << c.tab << "\nentry=" << c.entry << "\nship=" << c.ship << "\ncustom=" << c.custom
    << "\nlives=" << c.lives << "\nbombs=" << c.bombs << "\npower=" << c.power << "\noptions=" << c.options
    << "\noption_type=" << c.option_type << "\nmedal=" << c.medal << "\nshield=" << c.shield << "\nrank=" << rank
    << "\nset=" << (c.set ? 1 : 0) << "\nreplay=" << c.replay << "\nmoment=" << c.moment << "\n";
  return o.str();
}

PracticeChoice parse_choice(const std::string &text) {
  PracticeChoice c;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
    const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    const long long n = std::strtoll(v.c_str(), nullptr, k == "rank" ? 16 : 10);
    const int i = static_cast<int>(std::clamp<long long>(n, -1000000, 1000000));
    if (k == "tab") c.tab = std::clamp(i, 0, 2);
    else if (k == "entry") c.entry = std::max(0, i);
    else if (k == "ship") c.ship = std::max(0, i);
    else if (k == "custom") c.custom = std::max(0, i);
    else if (k == "lives") c.lives = std::max(0, i);
    else if (k == "bombs") c.bombs = std::max(0, i);
    else if (k == "power") c.power = std::max(0, i);
    else if (k == "options") c.options = std::max(0, i);
    else if (k == "option_type") c.option_type = std::max(0, i);
    else if (k == "medal") c.medal = std::max(0, i);
    else if (k == "shield") c.shield = std::max(0, i);
    else if (k == "rank") c.rank = static_cast<uint32_t>(std::clamp<long long>(n, 0, 0xFFFFFF));
    else if (k == "set") c.set = i != 0;
    else if (k == "replay") c.replay = v;
    else if (k == "moment") c.moment = static_cast<uint64_t>(std::max<long long>(0, n));
  }
  return c;
}

std::filesystem::path choice_path(const std::filesystem::path &data, const std::string &id) {
  return game_dir(data, id) / "practice.txt";
}

}  // namespace

void PracticeState::stop_all() {
  if (pictures) pictures->stop = true;
  if (ranks_stop) *ranks_stop = true;
  cancelled = true;  // a start being made: its credit dropped when it is done
  pending.reset();
  challenge_pending.reset();
  if (proof_stop) *proof_stop = true;
}

bool PracticeState::busy() const {
  auto running = [](const auto &f) { return f.valid() && f.wait_for(std::chrono::seconds(0)) != std::future_status::ready; };
  if (pictures_thread.joinable() && pictures && !pictures->done) return true;
  for (const auto &[sh, t] : pictures_retired)
    if (t.joinable() && !sh->done) return true;
  return running(ranks_job) || running(preview_job) || running(start_job) || running(proof_job);
}

void PracticeState::join_retired_pictures(bool all) {
  for (auto it = pictures_retired.begin(); it != pictures_retired.end();) {
    if (all || it->first->done) {
      if (it->second.joinable()) it->second.join();
      it = pictures_retired.erase(it);
    } else {
      ++it;
    }
  }
}

PracticeState::~PracticeState() {
  stop_all();
  if (pictures_thread.joinable()) pictures_thread.join();
  join_retired_pictures(true);
  if (ranks_job.valid()) ranks_job.wait();
  if (preview_job.valid()) preview_job.wait();
  if (start_job.valid()) start_job.wait();
  if (proof_job.valid()) proof_job.wait();
  seek.reset();
  for (PracticeEntryView &e : entries)
    if (e.picture) SDL_DestroyTexture(e.picture);
  if (replay_tex) SDL_DestroyTexture(replay_tex);
  if (moment_tex) SDL_DestroyTexture(moment_tex);
}

void App::practice_retire() {
  if (!practice_) return;
  practice_->stop_all();
  if (practice_->busy())
    practice_retired_.push_back(std::move(practice_));
  else
    practice_.reset();
}

PracticeState &App::practice() {
  if (!practice_ || practice_->game_id != game_id()) {
    practice_retire();
    practice_ = std::make_unique<PracticeState>();
    practice_->game_id = game_id();
    practice_->game = practice_game(game_id());
  }
  return *practice_;
}

bool App::practising() const { return practice_ && practice_->active && practice_->credit && !player_; }

void App::practice_open() {
  if (!machine_ || !game_) return;
  PracticeState &p = practice();
  if (!p.game) return;
  p.page = true;
  p.problem.clear();
  const std::string id = game_id();
  if (!p.board_set) {
    p.board.roms = machine_->roms();
    p.board.clock = rec_.clock;
    p.board.eeprom = saved_eeprom_;
    p.board.timing = wanted_timing();
    if (settings_.cpu_engine_auto) p.board.engine = [](ibara::Machine &m) { ibara::recomp::use_recompiler(m); };
    p.board_set = true;
  }
  // The rank's gauge as play draws it: Black Label's own, empty at 0xFFFFFF; the others' as the gadgets draw it, empty
  // at the top the difficulty gives (read from the board behind the menus; 0xE00000, the factory difficulty's, until
  // the game has put its table in place).
  p.rank_top = 0xFFFFFF;
  if (id != "ibarablk") {
    p.rank_top = 0xE00000;
    if (const GadgetMemory *gm = gadget_memory(id); gm && gm->rank_tops) {
      const uint32_t t = ram32(*machine_, gm->rank_tops + gm->rank_top_step * (ram8(*machine_, gm->difficulty) & 7));
      if (t > 0x100000 && t <= 0xFFFFFF) p.rank_top = t;
    }
  }
  // Each stage's start and boss, with what is usual there: at stage 1's start the game's own (measured: findings.md,
  // "The Practice screen"); further on, lives and bombs as a credit begins and the medal chain none, and
  // GUESS: the shot power, the options and the shield at their most, as a player who has got there mostly has them.
  const PracticeGame &g = *p.game;
  if (p.entries.empty()) {
    for (int s = 1; s <= g.stages; ++s)
      for (int b = 0; b < 2; ++b) {
        PracticeEntryView e;
        e.stage = s;
        e.boss = b == 1;
        const bool first = s == 1 && !e.boss;
        e.lives = std::min(kUsualLives, g.most_lives);
        e.bombs = g.has(PracticeValue::kBombs) ? std::min(kUsualBombs, g.most_bombs) : 0;
        e.medal = 0;
        e.power = g.has(PracticeValue::kPower) && !first ? g.most_power : 0;
        e.options = g.has(PracticeValue::kOptions) && !first ? g.most_options : 0;
        e.shield = g.has(PracticeValue::kShield) && !first ? g.most_shield : 0;
        p.entries.push_back(e);
      }
  }
  // The ranks: the file as it is at once, the replays not in it read on a worker.
  p.ranks = RankFile{};
  if (const std::string e = p.ranks.load(RankFile::path(opt_.data, id)); !e.empty()) warn("practice ranks: " + e);
  for (PracticeEntryView &e : p.entries) e.offer = rank_offer(p.ranks.all(), id, e.stage, e.boss);
  p.rank_replays = static_cast<int>(p.ranks.replays());
  if (!p.ranks_job.valid()) {
    p.ranks_stop = std::make_shared<std::atomic<bool>>(false);
    p.ranks_job = std::async(std::launch::async, [data = opt_.data, id, board = p.board, stop = p.ranks_stop,
                                                  low = !selftest_mode()] {
      if (low) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
      RankFile f;
      if (const std::string e = update_rank_file(data, id, board, f, [stop] { return stop->load(); }); !e.empty())
        warn("practice ranks: " + e);
      return f;
    });
  }
  // The pictures: those kept, then the rest made on a worker (a worker asked to stop before is let finish first).
  const std::filesystem::path cache = game_dir(opt_.data, id) / "cache";
  std::vector<int> want;
  for (size_t i = 0; i < p.entries.size(); ++i) {
    PracticeEntryView &e = p.entries[i];
    if (e.picture || e.picture_failed) continue;
    std::vector<uint32_t> pic;
    if (read_picture(picture_file(cache, static_cast<int>(i)), pic))
      picture_texture(e.picture, pic);
    else
      want.push_back(static_cast<int>(i));
  }
  p.join_retired_pictures(false);
  if (p.pictures_thread.joinable()) {
    // One asked to stop as the page was left may still be in a stage start, which cannot be stopped: let it run out
    // beside the new one rather than hold the menus up for it.
    p.pictures->stop = true;
    if (p.pictures->done)
      p.pictures_thread.join();
    else
      p.pictures_retired.emplace_back(std::move(p.pictures), std::move(p.pictures_thread));
  }
  p.pictures.reset();
  if (!want.empty()) {
    p.pictures = std::make_shared<PracticePictures>();
    p.pictures_thread = std::thread(make_pictures, p.pictures, p.board, id, want, cache, !selftest_mode());
  }
  // The player's own replays to take over from (not practice credits: their start was chosen, and their writes would
  // not be found again by a seek).
  p.replays.clear();
  for (ReplayEntry &e : list_replays(replays_dir(opt_.data, id)))
    if (e.problem.empty() && e.head.practice.empty() && e.head.game == id && e.head.frames > 0)
      p.replays.push_back(std::move(e));
  p.replay_tex_for = -1;
  p.open = -1;
  // What was chosen last, for this game.
  if (!p.choice_loaded) {
    p.choice_loaded = true;
    std::ifstream in(choice_path(opt_.data, id), std::ios::binary);
    if (in) {
      const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      ui_->set_practice_choice(parse_choice(text));
    } else {
      ui_->set_practice_choice(PracticeChoice{});
    }
  }
  // The page opens on the list of replays (never on the moments of one no longer open), on the replay taken over from
  // last where it is still there.
  int replay = 0;
  for (size_t i = 0; i < p.replays.size(); ++i)
    if (path_to_utf8(p.replays[i].file.filename()) == ui_->practice_choice().replay) replay = static_cast<int>(i);
  ui_->set_practice_place(0, replay, 0);
  challenge_list();  // the Challenges tab: the folder and the proofs, read again
}

void App::practice_stop_jobs() {
  if (!practice_) return;
  PracticeState &p = *practice_;
  if (p.pictures) p.pictures->stop = true;  // joined when the page opens again, or at the end
  if (p.ranks_stop) *p.ranks_stop = true;   // collected by practice_tick
  if (p.preview_job.valid()) p.preview_job.wait();
  p.preview_job = {};
  p.seek.reset();
  p.preview.reset();
  p.preview_player.reset();
  p.preview_at = 0;
  p.moment_tex_for = 0;
  p.open = -1;
  p.moments.clear();
  p.moments_raw.clear();
  p.moments_seen = 0;
}

void App::practice_leave() {
  if (!practice_) return;
  practice_->page = false;
  practice_cancel();
  practice_stop_jobs();
  practice_save_choice();
}

void App::practice_save_choice() {
  if (!ui_ || !game_ || !practice_game(game_id())) return;
  ui_->practice_changed = false;
  const std::filesystem::path file = choice_path(opt_.data, game_id());
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << choice_file_text(ui_->practice_choice());
  if (!out) warn("practice: " + path_to_utf8(file) + " could not be written");
}

void App::practice_start_now(const PracticeSetup &setup, const std::optional<Challenge> &challenge) {
  if (!machine_ || !game_) return;
  PracticeState &p = practice();
  if (!p.game || !p.board_set) return;
  practice_save_choice();
  p.problem.clear();
  p.making_what = challenge ? challenge_shown(challenge->name, kNameMost) : entry_label(setup.stage, setup.boss);
  p.start_t0 = ui_now();
  if (p.start_job.valid()) {
    // A start let go is still being made: this one follows it.
    if (p.cancelled) {
      p.pending = setup;
      p.challenge_pending = challenge;
    }
    return;
  }
  p.challenge_making = challenge;
  // A challenge starts on the board that is the same for everyone (challenge_board), not the player's own.
  const PracticeBoard board = challenge ? challenge_board(p.board.roms, ibara::Machine::CpuTiming::cache, p.board.engine)
                                        : p.board;
  if (setup.boss && ++p.kept_bosses > kKeptBossesMost) {
    p.keep.clear();
    p.kept_bosses = 1;
  }
  p.cancelled = false;
  p.making = std::make_unique<PracticeCredit>();
  p.making_setup = setup;
  p.report = PracticeReport{};
  if (p.pictures) p.pictures->hold = true;  // the start has the computer to itself
  PracticeState *ps = &p;
  p.start_job = std::async(std::launch::async, [ps, board, setup] {
    return practice_start(board, ps->game_id, setup, *ps->making, &ps->report, &ps->keep);
  });
}

void App::practice_cancel() {
  if (!practice_ || !practice_->start_job.valid()) return;
  practice_->cancelled = true;
  practice_->pending.reset();
  practice_->challenge_pending.reset();
}

void App::practice_open_replay(int index) {
  if (!machine_ || !practice_) return;
  PracticeState &p = *practice_;
  if (index < 0 || index >= static_cast<int>(p.replays.size())) return;
  if (p.preview_job.valid()) p.preview_job.wait();
  p.preview_job = {};
  p.seek.reset();
  p.preview.reset();
  p.preview_player.reset();
  p.preview_at = 0;
  p.moment_tex_for = 0;
  p.moments.clear();
  p.moments_raw.clear();
  p.moments_seen = 0;
  p.run_problem.clear();
  p.open = index;
  const std::filesystem::path file = p.replays[static_cast<size_t>(index)].file;
  // Its moment taken over last, selected when it is found (practice_tick).
  p.want_moment = path_to_utf8(file.filename()) == ui_->practice_choice().replay ? ui_->practice_choice().moment : 0;
  Replay r;
  if (std::string e = load_replay(file, r); !e.empty() || r.game != game_id()) {
    p.run_problem = e.empty() ? "it is from another game" : e;
    warn("practice: the replay " + path_to_utf8(file) + " cannot be opened: " + p.run_problem);
    return;
  }
  p.open_replay = r;
  ReplaySeek::Options o;
  o.replay_file = file;
  o.background = !selftest_mode();
  o.recompiler = settings_.cpu_engine_auto;
  p.seek = std::make_unique<ReplaySeek>(r, machine_->roms(), o);
  // The board the moments are shown on (and taken over from), powered on as the replay's was.
  p.preview = std::make_unique<ibara::Machine>(machine_->roms(), r.clock);
  p.preview->set_sound_recording(true);
  p.preview->set_cpu_timing(r.cpu_timing);
  if (settings_.cpu_engine_auto) ibara::recomp::use_recompiler(*p.preview);
  p.preview->set_eeprom(r.eeprom);
  // Made on the thread the board behind the menus plays on: that board must still run its blocks (jit_run_here).
  jit_run_here();
  p.preview_player = std::make_unique<ReplayPlayer>(r);
}

void App::practice_take_over() {
  if (!machine_ || !practice_) return;
  PracticeState &p = *practice_;
  const uint64_t f = ui_->practice_choice().moment;
  if (!p.seek || p.open < 0 || f == 0 || f > p.open_replay.frames) return;
  if (p.preview_job.valid()) p.preview_job.get();
  p.preview_job = {};
  if (p.preview_at != f && !seek_preview(p, f)) {
    ui_->toast(tr(S::kPracticeNotReached));
    audio_.ui(UiSound::kLocked);
    return;
  }
  auto c = std::make_unique<PracticeCredit>();
  c->game = game_id();
  c->machine = std::move(p.preview);
  {
    std::vector<uint32_t> pic;
    upright_picture(c->machine->screen(), pic);
    p.taken_sum = picture_sum(pic);
  }
  const std::string name = path_to_utf8(p.replays[static_cast<size_t>(p.open)].file.filename());
  c->recording = cut_replay(p.open_replay, f, "take over at " + std::to_string(f) + " of " + name);
  c->keep_start();
  p.preview_player.reset();
  p.preview_at = 0;
  std::string what = shown_length(static_cast<double>(f) / kFrameRate);
  for (const PracticeMomentView &m : p.moments)
    if (m.frame == f) what = m.label + "  " + m.time;
  p.last_setup.reset();
  p.last_take_over = f;
  p.last_seconds = 0;
  begin_practice(std::move(c), what);
}

void App::practice_take_over_here() {
  if (!player_ || !machine_ || !game_ || !practice_game(game_id())) return;
  Replay r;
  if (std::string e = load_replay(playing_file_, r); !e.empty()) {
    ui_->toast(format(tr(S::kReplayReadFailed), {e}));
    audio_.ui(UiSound::kLocked);
    return;
  }
  const uint64_t f = machine_->frame();
  if (f == 0 || f > r.frames) return;
  auto c = std::make_unique<PracticeCredit>();
  c->game = game_id();
  c->recording = cut_replay(r, f, "take over at " + std::to_string(f) + " of " + path_to_utf8(playing_file_.filename()));
  c->machine = std::move(machine_);
  c->keep_start();
  PracticeState &p = practice();
  p.last_setup.reset();
  p.last_take_over = f;
  p.last_seconds = 0;
  begin_practice(std::move(c), shown_length(static_cast<double>(f) / kFrameRate));
}

void App::begin_practice(std::unique_ptr<PracticeCredit> c, const std::string &what) {
  PracticeState &p = practice();
  practice_stop_jobs();  // the page's work waits while the player plays
  collect_save_job(true);
  if (player_) {
    player_.reset();  // a replay's board: its scores were never the player's
    replay_done_ = false;
    bar_ = Bar{};  // its bar goes with it (its seek once the replays page is not open: the loop closes it)
  } else {
    finish_credit();
    save_eeprom_now();
  }
  machine_ = std::move(c->machine);
  rec_ = c->recording;
  p.credit = std::move(c);
  // Another timeline (the replay watched before, its states kept for clips, is not this one): app_clips.cpp.
  clip_states_from_board(machine_->frame() == p.credit->start_frame ? &p.credit->start_state() : nullptr, false);
  p.active = true;
  p.what = what;
  p.tries = 1;
  p.best = -1;
  p.prompt_until = 0;
  p.watch.reset(game_id());
  p.watched.clear();
  p.challenge.reset();  // a challenge's start says so after this (challenge_begin)
  p.challenge_ended = false;
  p.proof_replay.clear();
  // The board is one the player plays from here: told to the story, the gadgets and the achievements (which report
  // nothing for it: earns() is false).
  story_.attach(*machine_, game_id());
  story_.state_loaded();
  gadgets_.reset(game_id(), opt_.data);
  ach_.board(game_id());
  eeprom_from_state_ = false;
  fast_ = slow_ = stepping_ = false;
  steps_ = 0;
  ahead_shown_ = false;
  update_picture();
  hud_ = find_hud(machine_->work_ram());
  audio_.clear();
  input_.release_forced();
  input_.release_keys();
  test_frames_ = 0;
  restart_ = Restart{};
  pacer_.reset();
  frames_since_save_check_ = 0;
  mode_ = Mode::kGame;
  audio_.set_game_level(1);
  if (fullscreen_) SDL_HideCursor();
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  queued_avg_ = queue_target_;
}

void App::practice_again() {
  if (!practising() || !machine_) return;
  PracticeState &p = *practice_;
  finish_credit();  // the try's replay, kept like any other
  p.credit->machine = std::move(machine_);
  const std::string e = p.credit->again();
  jit_run_here();  // the start loaded: its recompiler let its blocks go
  machine_ = std::move(p.credit->machine);
  if (!e.empty()) {
    warn("practice: start again: " + e);
    ui_->toast(format(tr(S::kPracticeFailed), {e}));
    audio_.ui(UiSound::kLocked);
    return;
  }
  rec_ = p.credit->recording;
  // The try before is another timeline: its states kept for clips go (app_clips.cpp).
  clip_states_from_board(machine_->frame() == p.credit->start_frame ? &p.credit->start_state() : nullptr, false);
  ++p.tries;
  p.prompt_until = 0;
  p.watch.reset(game_id());
  p.watched.clear();
  if (p.challenge) {  // judged afresh from its start
    p.judge.begin(*p.challenge, p.credit->start_frame);
    p.challenge_ended = false;
    p.proof_replay.clear();
    ui_->open(Page::kPause);  // the end page goes: the menus as Start again from the pause menu leaves them
  }
  story_.attach(*machine_, game_id());
  story_.state_loaded();
  gadgets_.reset(game_id(), opt_.data);
  ach_.board(game_id());
  fast_ = slow_ = stepping_ = false;
  steps_ = 0;
  ahead_shown_ = false;
  update_picture();
  hud_ = find_hud(machine_->work_ram());
  audio_.clear();
  input_.release_forced();
  pacer_.reset();
  mode_ = Mode::kGame;
  audio_.set_game_level(1);
  if (fullscreen_) SDL_HideCursor();
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  queued_avg_ = queue_target_;
  audio_.ui(UiSound::kConfirm, 1.1f);
}

void App::practice_change() {
  if (!practising()) return;
  const std::optional<Challenge> c = practice_->challenge;
  practice_end();
  restart_machine();  // the try's replay kept, and the board behind the menus powered on again
  ui_->open(Page::kTitle);
  ui_->push(Page::kPractice);
  practice_open();
  if (c) challenge_select(*c);  // a challenge's: back to it, on the Challenges tab
}

void App::practice_end() {
  if (!practice_) return;
  practice_->active = false;
  practice_->credit.reset();
  practice_->prompt_until = 0;
  practice_->challenge.reset();
  practice_->challenge_ended = false;
}

void App::practice_after_frame() {
  PracticeState &p = *practice_;
  p.watched.clear();
  p.watch.after_frame(*machine_, p.watched);
  if (p.challenge && !p.challenge_ended) {
    p.judge.after_frame(*machine_, p.watched);
    if (p.judge.decided()) challenge_decided();
  }
  for (const Moment &m : p.watched)
    if (m.kind == MomentKind::kLifeLost || m.kind == MomentKind::kGameOver) p.prompt_until = ui_now() + kPromptSeconds;
  if (machine_->frame() % 30 == 0) {
    const HudText h = find_hud(machine_->work_ram());
    if (h.found) p.best = std::max(p.best, h.score1);
  }
}

bool App::practice_replay_picture(int index) {
  if (!practice_) return false;
  PracticeState &p = *practice_;
  if (index < 0 || index >= static_cast<int>(p.replays.size())) return false;
  p.replay_tex_for = index;
  std::vector<uint32_t> pic;
  if (!load_replay_picture(p.replays[static_cast<size_t>(index)].file, pic) || !picture_texture(p.replay_tex, pic)) {
    p.replay_tex_for = -1;
    return false;
  }
  return true;
}

std::string App::practice_moments_now(int index, double seconds) {
  if (!practice_) return "no practice";
  PracticeState &p = *practice_;
  practice_open_replay(index);
  if (!p.seek) return "the replay did not open" + (p.run_problem.empty() ? "" : ": " + p.run_problem);
  const uint64_t t0 = SDL_GetTicksNS();
  while (!p.seek->moments_complete() && p.seek->problem().empty() &&
         static_cast<double>(SDL_GetTicksNS() - t0) / 1e9 < seconds)
    SDL_Delay(20);
  if (!p.seek->moments_complete())
    return "its moments did not come" + (p.seek->problem().empty() ? "" : ": " + p.seek->problem());
  p.moments_raw = p.seek->moments();
  p.moments_seen = p.moments_raw.size();
  p.moments = practice_moments(p.moments_raw);
  if (p.moments.empty()) return "no moment";
  p.want_moment = 0;
  ui_->set_practice_place(1, index, 0);
  // The worker plays on to the replay's end after its moments are known: the first one's state is waited for.
  const uint64_t f = p.moments[0].frame;
  while (p.seek->reached() < f && static_cast<double>(SDL_GetTicksNS() - t0) / 1e9 < seconds) SDL_Delay(20);
  if (!seek_preview(p, f)) return "the moment's frame " + std::to_string(f) + " not reached";
  std::vector<uint32_t> pic;
  upright_picture(p.preview->screen(), pic);
  if (!picture_texture(p.moment_tex, pic)) return "no texture";
  p.moment_tex_for = p.preview_at;
  p.moment_sum = picture_sum(pic);
  return "";
}

bool App::practice_tick() {
  // What was let go, once its workers are done.
  std::erase_if(practice_retired_, [](const std::unique_ptr<PracticeState> &s) { return !s->busy(); });
  if (!practice_) return false;
  PracticeState &p = *practice_;
  bool any = false;
  p.join_retired_pictures(false);
  if (ui_->practice_changed) practice_save_choice();
  // A start made.
  if (p.start_job.valid() && p.start_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const std::string e = p.start_job.get();
    if (p.pictures) p.pictures->hold = false;
    any = true;
    if (p.cancelled) {
      p.making.reset();
      p.cancelled = false;
      if (p.pending) {
        const PracticeSetup s = *p.pending;
        const std::optional<Challenge> c = p.challenge_pending;
        p.pending.reset();
        p.challenge_pending.reset();
        practice_start_now(s, c);
      }
    } else if (!e.empty()) {
      p.making.reset();
      p.problem = e;
      warn("practice: the start could not be made: " + e);
      audio_.ui(UiSound::kLocked);
    } else {
      p.last_setup = p.making_setup;
      p.last_report = p.report;
      p.last_take_over = 0;
      p.last_seconds = p.making->made_seconds;
      const std::optional<Challenge> c = p.challenge_making;
      begin_practice(std::move(p.making), p.making_what);
      if (c) challenge_begin(*c);
    }
  }
  // Pictures made.
  if (p.pictures) {
    std::vector<std::pair<int, std::vector<uint32_t>>> made;
    {
      const std::lock_guard<std::mutex> l(p.pictures->mutex);
      made.swap(p.pictures->made);
    }
    for (auto &[entry, pic] : made) {
      if (entry < 0 || entry >= static_cast<int>(p.entries.size())) continue;
      PracticeEntryView &e = p.entries[static_cast<size_t>(entry)];
      if (pic.empty())
        e.picture_failed = true;
      else
        picture_texture(e.picture, pic);
      any = true;
    }
  }
  // The ranks read.
  if (p.ranks_job.valid() && p.ranks_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    p.ranks = p.ranks_job.get();
    for (PracticeEntryView &e : p.entries) e.offer = rank_offer(p.ranks.all(), p.game_id, e.stage, e.boss);
    p.rank_replays = static_cast<int>(p.ranks.replays());
    any = true;
  }
  if (!p.page || mode_ != Mode::kMenu || ui_->page() != Page::kPractice) {
    // In practice: the moment's choice runs out.
    if (p.prompt_until > 0 && ui_now() >= p.prompt_until) {
      p.prompt_until = 0;
      any = true;
    }
    return any;
  }
  // From your own run: the replay selected's picture, the moments found so far, the moment selected's picture.
  if (!ui_->practice_moments_open()) {
    const int sel = ui_->practice_replay();
    if (sel != p.replay_tex_for && sel >= 0 && sel < static_cast<int>(p.replays.size())) {
      practice_replay_picture(sel);
      any = true;
    }
  }
  if (p.seek) {
    const std::vector<Moment> ms = p.seek->moments();
    if (ms.size() != p.moments_seen) {
      p.moments_seen = ms.size();
      p.moments_raw = ms;
      p.moments = practice_moments(ms);
      any = true;
    }
    // The moment taken over last, selected once it is listed (unless the player has moved meanwhile).
    if (p.want_moment && ui_->practice_moments_open()) {
      for (size_t i = 0; i < p.moments.size(); ++i)
        if (p.moments[i].frame == p.want_moment) {
          if (ui_->practice_moment() == 0) ui_->set_practice_place(1, ui_->practice_replay(), static_cast<int>(i));
          p.want_moment = 0;
          any = true;
          break;
        }
      if (p.want_moment && p.seek->moments_complete()) p.want_moment = 0;  // not among them
    }
    if (const std::string e = p.seek->problem(); !e.empty() && p.run_problem.empty()) p.run_problem = e;
  }
  if (p.preview_job.valid() && p.preview_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    if (p.preview_job.get() && p.preview) {
      std::vector<uint32_t> pic;
      upright_picture(p.preview->screen(), pic);
      if (picture_texture(p.moment_tex, pic)) {
        p.moment_tex_for = p.preview_at;
        p.moment_sum = picture_sum(pic);
      }
    }
    p.preview_job = {};
    any = true;
  }
  if (ui_->practice_moments_open() && p.seek && p.preview && !p.preview_job.valid()) {
    const int sel = ui_->practice_moment();
    if (sel >= 0 && sel < static_cast<int>(p.moments.size())) {
      const uint64_t f = p.moments[static_cast<size_t>(sel)].frame;
      if (f != p.preview_at && p.seek->reached() >= f) {
        PracticeState *ps = &p;
        p.preview_job_frame = f;
        p.preview_job = std::async(std::launch::async, [ps, f] { return seek_preview(*ps, f); });
      }
    }
  }
  return any;
}

PracticeView App::practice_view() const {
  PracticeView v;
  const PracticeGame *g = game_ ? practice_game(game_->id) : nullptr;
  if (!g || !machine_) return v;
  v.known = true;
  v.game = game_->id;
  v.stages = g->stages;
  v.ships = std::max(1, g->ships);
  v.customs = g->customs;
  v.option_types = g->has(PracticeValue::kOptionType) ? g->option_types : 0;
  v.most_lives = g->most_lives;
  v.most_bombs = g->most_bombs;
  v.most_power = g->most_power;
  v.most_options = g->most_options;
  v.most_medal = g->most_medal;
  v.most_shield = g->most_shield;
  v.has_bombs = g->has(PracticeValue::kBombs);
  v.has_power = g->has(PracticeValue::kPower);
  v.has_options = g->has(PracticeValue::kOptions);
  v.has_medal = g->has(PracticeValue::kMedal);
  v.has_shield = g->has(PracticeValue::kShield);
  v.power_by_items = g->power_items;
  v.own_gauge = game_->id == "ibarablk";
  {
    const Binding &b = settings_.controls.bind[static_cast<size_t>(bind_index(Sys::kPracticeAgain))];
    v.again_key = !b.keys.empty() ? key_label(b.keys.front()) : !b.pad.empty() ? pad_label(b.pad.front()) : "";
  }
  const PracticeState *p = practice_ && practice_->game_id == game_->id ? practice_.get() : nullptr;
  if (!p) return v;
  v.rank_top = p->rank_top;
  v.entries = p->entries;
  for (const PracticeEntryView &e : p->entries) v.pictures_made += e.picture || e.picture_failed ? 1 : 0;
  v.ranks_reading = p->ranks_job.valid();
  v.rank_replays = p->rank_replays;
  if (mode_ == Mode::kMenu && ui_->page() == Page::kPractice) {
    v.replays.reserve(p->replays.size());
    for (const ReplayEntry &e : p->replays) {
      PracticeReplayView r;
      r.name = path_to_utf8(e.file.filename());
      r.date = shown_date(e.head.recorded);
      r.clock = shown_clock(e.head.recorded);
      r.length = shown_length(e.head.seconds());
      r.stage = e.head.stage;
      r.score = e.head.score;
      r.casual = e.head.casual;
      v.replays.push_back(std::move(r));
    }
    v.replay_open = p->open;
    v.moments = p->moments;
    v.moments_complete = p->seek ? p->seek->moments_complete() : p->open >= 0;
    v.reached = p->seek && p->seek->frames() ? std::clamp(static_cast<float>(p->seek->reached()) /
                                                              static_cast<float>(p->seek->frames()),
                                                          0.0f, 1.0f)
                                             : 0.0f;
    v.moment_picture = p->moment_tex_for ? p->moment_tex : nullptr;
    v.moment_picture_for = p->moment_tex_for;
    v.replay_picture = p->replay_tex_for >= 0 ? p->replay_tex : nullptr;
    v.run_problem = p->run_problem;
  }
  v.preparing = p->start_job.valid() && (!p->cancelled || p->pending.has_value());
  v.preparing_seconds = std::max(0.0f, ui_now() - p->start_t0);
  v.preparing_what = format(tr(S::kPracticePreparingStage), {p->making_what});
  if (p->start_job.valid() && p->making_setup.boss)
    v.preparing_what += ". " + std::string(tr(S::kPracticePreparingBoss));
  v.problem = p->problem;
  v.active = p->active && !player_;
  v.what = p->what;
  v.tries = p->tries;
  v.best = p->best;
  v.prompt = p->prompt_until > 0 ? std::clamp((p->prompt_until - ui_now()) / kPromptSeconds, 0.0f, 1.0f) : 0.0f;
  return v;
}

}  // namespace rg
