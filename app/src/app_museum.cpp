// The museum (app.h; its page in ui_museum.cpp): the game's own pictures and sounds, from the museum's engine (museum.h).
// The first visit makes the catalogue on this PC (MuseumJob, a private copy of the machine on worker threads) and keeps
// it in {data}/<game>/cache; later visits take it from there at once. While the pictures are made the sounds are read
// on a thread of their own (museum_sounds, a few seconds), so the music room is ready long before the pictures are.
//
// A sound plays on a sound chip of its own (PhrasePlayer, the machine's own YMZ770), fed to the museum's stream
// (Audio::push_museum) a little ahead of the device. Loop or once is the player's: a piece keyed on with the loop bit
// loops as the chip loops it; turned to once while it plays, it ends at the end of the pass under way; turned to loop
// after it was keyed on once, it starts again where it ends.
#include <algorithm>
#include <chrono>
#include <cmath>

#include "app.h"
#include "data_dir.h"
#include "run_log.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr uint32_t kAhead = MuseumView::kAhead;  // samples kept queued: 0.3 s
constexpr size_t kFirstKept = 16000;        // the first second of a sound, kept for the self-test
constexpr size_t kRecentKept = 16000;       // the last second given, for the meter
// A job reading the cache goes from nothing done to all of it at once; one making the catalogue counts its frames up.
// Some frames counted, or this long without the cache read, and it is the first visit. (Real time, not the menus':
// a slow disk is slow however fast the menus' loop goes.)
constexpr uint64_t kEarlyAfterNs = 2000000000ull;

}  // namespace

void App::museum_reset() {
  museum_stop();
  museum_waits_ = false;
  museum_job_.cancel();
  museum_job_on_ = false;
  // A read of the sounds under way (its own copy of the ROM) ends by itself: letting go of it here would wait for it.
  if (museum_early_.valid()) museum_let_go_.push_back(std::move(museum_early_));
  museum_early_ = {};
  for (MuseumView::Picture &p : museum_view_.pictures)
    for (SDL_Texture *t : p.frames)
      if (t) SDL_DestroyTexture(t);
  museum_view_ = MuseumView{};
  museum_sounds_.clear();
  museum_rom_.clear();
  museum_rom_.shrink_to_fit();
  museum_problem_.clear();
  museum_from_cache_ = false;
  museum_game_ = nullptr;
}

void App::museum_open() {
  const GameDesc *game = ui_->shelf_game();
  if (!game || !game_ || !machine_) return;
  if (museum_game_ == game) {
    // Made already, or being made; or its making put off when play began (museum_tick): begun again, from the start
    // (the job cannot be taken up where it stopped), the sounds read meanwhile kept.
    if (museum_view_.has && !museum_job_on_ && !museum_waits_ && !museum_view_.pictures_ready) {
      museum_view_.failed = false;
      museum_begin();
      runlog::line(std::string("museum: its making begun again for ") + game->title_en);
    }
    return;
  }
  museum_reset();
  museum_game_ = game;
  museum_view_.has = museum_recipe(*game) != nullptr;
  if (!museum_view_.has) return;
  museum_begin();
  runlog::line(std::string("museum: opened for ") + game->title_en);
}

void App::museum_begin() {
  museum_job_t0_ = SDL_GetTicksNS();
  if (museum_game_ == game_)
    museum_start(machine_->roms());
  else
    museum_waits_ = true;  // museum_tick reads its set
}

void App::museum_start(const ibara::Roms &roms) {
  if (museum_rom_.empty()) museum_rom_ = roms.sound;
  museum_job_.start(*museum_game_, roms, game_dir(opt_.data, museum_game_->id) / "cache");
  museum_job_on_ = true;
}

void App::museum_sounds_shown(const std::vector<MuseumSound> &sounds) {
  museum_view_.sounds.clear();
  museum_view_.sounds.reserve(sounds.size());
  for (const MuseumSound &s : sounds)
    museum_view_.sounds.push_back({s.title, static_cast<int>(s.kind), s.phrase, s.samples, s.loops});
  museum_view_.sounds_ready = !sounds.empty();
}

void App::museum_take(MuseumCatalogue cat) {
  museum_from_cache_ = cat.from_cache;
  // The catalogue's sounds are the ones read early, in the same order: a piece playing goes on.
  if (!cat.sounds.empty()) {
    museum_sounds_ = std::move(cat.sounds);
    museum_sounds_shown(museum_sounds_);
  }
  for (const MuseumPicture &p : cat.pictures) {
    MuseumView::Picture v;
    v.title = p.title;
    v.kind = static_cast<int>(p.kind);
    v.ticks = p.ticks;
    if (!p.frames.empty()) {
      v.w = p.frames.front().w;
      v.h = p.frames.front().h;
    }
    for (const ArtImage &im : p.frames)
      if (SDL_Texture *t = texture_of(renderer_, im)) v.frames.push_back(t);
    if (!v.frames.empty()) museum_view_.pictures.push_back(std::move(v));
  }
  museum_view_.making = false;
  museum_view_.progress = 1;
  museum_view_.pictures_ready = true;
  museum_view_.failed = museum_view_.pictures.empty() && museum_view_.sounds.empty();
  museum_view_.partly = !museum_view_.failed && !museum_problem_.empty();
  runlog::line("museum: " + std::to_string(museum_view_.pictures.size()) + " pictures and " +
               std::to_string(museum_view_.sounds.size()) + " sounds " +
               (museum_from_cache_ ? "from the cache" : "made from the set") +
               (museum_problem_.empty() ? std::string() : " (" + museum_problem_ + ")"));
}

void App::museum_tick() {
  // Not opened yet for this game: whether it has one at all.
  if (!museum_game_) museum_view_.has = game_ && machine_ && museum_recipe(*game_) != nullptr;
  if (museum_waits_ && mode_ != Mode::kMenu) museum_waits_ = false;  // put off for play, as the making below
  if (museum_waits_ && !museum_load_.valid()) {
    const auto kept = settings_.rom_set.find(museum_game_->id);
    const std::filesystem::path path = path_from_utf8(kept == settings_.rom_set.end() ? std::string() : kept->second);
    museum_load_for_ = museum_game_;
    museum_load_ = std::async(std::launch::async, [game = museum_game_, path]() -> std::shared_ptr<const ibara::Roms> {
      RomSetResult r = read_rom_set(path, game);
      if (!r.problems.empty() || r.game != game) return nullptr;
      const ibara::Game *machine_game = ibara::find_game(game->mame_set);
      return std::make_shared<const ibara::Roms>(
          ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                  r.files.data[3], machine_game ? *machine_game : ibara::game_ibara()));
    });
  }
  if (museum_waits_ && SDL_GetTicksNS() - museum_job_t0_ >= kEarlyAfterNs) museum_view_.making = true;  // a slow disk
  if (museum_load_.valid() && museum_load_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const std::shared_ptr<const ibara::Roms> roms = museum_load_.get();
    if (museum_waits_ && museum_load_for_ == museum_game_) {
      museum_waits_ = false;
      if (roms) {
        museum_start(*roms);
      } else {
        museum_view_.failed = true;
        museum_view_.making = false;
        runlog::warn(std::string("museum: the ROM set of ") + museum_game_->title_en + " cannot be read");
      }
      poke();
    }
  }
  // Play begun (a credit, a replay) while the first visit's catalogue is still being made: its runs (a thread each,
  // flat out) would take the game's computer, and its pictures' textures be made in the middle of play. It stops; the
  // museum opened again begins it again (museum_open). (The sounds' read, a few seconds and with no way to stop it,
  // finishes on its own.)
  if (museum_job_on_ && mode_ != Mode::kMenu) {
    museum_job_.cancel();
    museum_job_on_ = false;
    museum_view_.making = false;
    museum_view_.progress = 0;
    runlog::line("museum: its making put off for play");
  }
  if (museum_job_on_) {
    if (museum_job_.done()) {
      museum_job_on_ = false;
      MuseumCatalogue cat = museum_job_.take();
      museum_problem_ = museum_job_.problem();
      if (!museum_problem_.empty()) runlog::warn("museum: " + museum_problem_);
      museum_take(std::move(cat));
      poke();
    } else {
      const float p = museum_job_.progress();
      museum_view_.progress = p;
      if ((p > 0 && p < 1) || SDL_GetTicksNS() - museum_job_t0_ >= kEarlyAfterNs) {
        // Not in the cache: the first visit. The sounds on a thread of their own meanwhile.
        museum_view_.making = true;
        if (!museum_early_.valid() && !museum_view_.sounds_ready && museum_game_)
          museum_early_ = std::async(std::launch::async, [game = museum_game_, rom = museum_rom_] {
            return museum_sounds(*game, rom);
          });
      }
    }
  }
  std::erase_if(museum_let_go_, [](auto &f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
  if (museum_early_.valid() && museum_early_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    std::vector<MuseumSound> early = museum_early_.get();
    if (!museum_view_.sounds_ready && !early.empty()) {
      museum_sounds_ = std::move(early);
      museum_sounds_shown(museum_sounds_);
      poke();
    }
  }
  // The museum's sound is heard in the Collection alone, its records too.
  if (museum_player_ && (mode_ != Mode::kMenu || (ui_->page() != Page::kMuseum && ui_->page() != Page::kRecords))) museum_stop();
  if (museum_player_) museum_feed();
}

void App::museum_play(int index) {
  if (index < 0 || index >= static_cast<int>(museum_sounds_.size()) || museum_rom_.empty()) return;
  audio_.clear_museum();
  // A chip of its own for each piece, from its power-on: what plays is the phrase alone, as the game keys it on.
  museum_player_ = std::make_unique<PhrasePlayer>(museum_rom_);
  MuseumSound s = museum_sounds_[static_cast<size_t>(index)];
  s.loops = museum_view_.loop;
  museum_chip_loops_ = s.loops;
  museum_player_->start(s);
  museum_view_.playing = index;
  museum_view_.played = 0;
  museum_view_.levels.fill(0);
  museum_given_ = museum_pass_ = 0;
  museum_ended_ = false;
  museum_first_.clear();
  museum_recent_.clear();
  museum_feed();
}

void App::museum_stop() {
  museum_player_.reset();
  audio_.clear_museum();
  museum_view_.playing = -1;
  museum_view_.played = 0;
  museum_view_.levels.fill(0);
  museum_ended_ = false;
}

void App::museum_feed() {
  if (!museum_player_ || museum_view_.playing < 0) return;
  const MuseumSound &s = museum_sounds_[static_cast<size_t>(museum_view_.playing)];
  // A pass: the phrase once through (its own length; a phrase keyed on once ends a sample later).
  const uint64_t pass = std::max<uint64_t>(1, museum_chip_loops_ ? s.samples : uint64_t{s.samples} + 1);
  const int queued = audio_.museum_queued();
  std::vector<int16_t> chunk;
  uint64_t want = museum_ended_ || queued >= static_cast<int>(kAhead) ? 0 : kAhead - static_cast<uint64_t>(queued);
  while (want > 0) {
    const uint64_t to_end = museum_pass_ + pass - museum_given_;
    const uint32_t n = static_cast<uint32_t>(std::min(want, to_end));
    museum_player_->render(chunk, n);
    museum_given_ += n;
    want -= n;
    if (museum_given_ < museum_pass_ + pass) continue;
    // The end of a pass: on, again from the top, or the end, as the player has it now.
    museum_pass_ = museum_given_;
    if (!museum_view_.loop) {
      museum_ended_ = true;
      break;
    }
    if (!museum_chip_loops_) {  // keyed on once: started again where it ended
      MuseumSound again = s;
      again.loops = false;
      museum_player_ = std::make_unique<PhrasePlayer>(museum_rom_);
      museum_player_->start(again);
    }
  }
  if (!chunk.empty()) {
    audio_.push_museum(chunk);
    if (museum_ended_) audio_.flush_museum();  // its end: the resampler's last samples let through
    if (museum_first_.size() < kFirstKept)
      museum_first_.insert(museum_first_.end(), chunk.begin(),
                           chunk.begin() + static_cast<std::ptrdiff_t>(std::min(chunk.size(), kFirstKept - museum_first_.size())));
    museum_recent_.insert(museum_recent_.end(), chunk.begin(), chunk.end());
    if (museum_recent_.size() > kRecentKept)
      museum_recent_.erase(museum_recent_.begin(),
                           museum_recent_.begin() + static_cast<std::ptrdiff_t>(museum_recent_.size() - kRecentKept));
  }
  // Heard so far: given, less what still waits for the device.
  const uint64_t waiting = static_cast<uint64_t>(audio_.museum_queued());
  museum_view_.played = museum_given_ > waiting ? museum_given_ - waiting : 0;
  // The meter: the level of each sixtieth of a second up to what is heard now.
  const size_t lag = std::min<size_t>(museum_recent_.size(), static_cast<size_t>(waiting));
  const size_t head = museum_recent_.size() - lag;
  constexpr size_t kBar = MuseumView::kRate / 60;
  for (size_t b = 0; b < museum_view_.levels.size(); ++b) {
    const size_t back = (museum_view_.levels.size() - 1 - b) * kBar;
    double sum = 0;
    size_t n = 0;
    for (size_t i = 0; i < kBar && head >= back + i + 1; ++i) {
      const double v = museum_recent_[head - back - i - 1];
      sum += v * v;
      ++n;
    }
    const float rms = n ? static_cast<float>(std::sqrt(sum / static_cast<double>(n))) : 0.0f;
    museum_view_.levels[b] = std::clamp(std::sqrt(rms / 2500.0f), 0.0f, 1.0f);  // as loud as it sounds, not as it measures
  }
  if (museum_ended_ && waiting == 0) {  // played out
    museum_player_.reset();
    museum_view_.playing = -1;
    museum_view_.played = 0;
    museum_view_.levels.fill(0);
    museum_ended_ = false;
    poke();
  }
}

}  // namespace rg
