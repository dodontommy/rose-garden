#include "card_art.h"

#include <chrono>

#include "data_dir.h"
#include "romset.h"
#include "utf8.h"

namespace rg {
namespace {

SDL_Texture *texture_of(SDL_Renderer *r, const ArtImage &im) {
  SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, im.w, im.h);
  if (t) {
    SDL_UpdateTexture(t, nullptr, im.px.data(), im.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);  // whole-number scales, sharp pixels
  }
  return t;
}

// The set remembered for `game`, read and checked as its own, as the machine for it takes it; none when it is not
// right (its card then stays plain; choosing it says what is wrong).
std::optional<ibara::Roms> read_roms(const std::filesystem::path &path, const GameDesc &game) {
  RomSetResult r = read_rom_set(path, &game);
  if (!r.problems.empty() || r.game != &game) return std::nullopt;
  const ibara::Game *machine_game = ibara::find_game(game.mame_set);
  return ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                 r.files.data[3], machine_game ? *machine_game : ibara::game_ibara());
}

}  // namespace

CardArt::~CardArt() {
  job_.cancel();
  if (reading_.valid()) reading_.wait();
  release();
}

void CardArt::release() {
  for (auto &[id, t] : tex_)
    if (t) SDL_DestroyTexture(t);
  tex_.clear();
}

std::vector<SDL_Texture *> CardArt::textures(SDL_Renderer *r, const std::filesystem::path &data_dir,
                                             const GameDesc *running, const std::map<std::string, std::string> &has_set) {
  const auto all = games();
  std::vector<SDL_Texture *> out(all.size(), nullptr);
  for (size_t i = 0; i < all.size(); ++i) {
    const GameDesc &g = all[i];
    const auto set = has_set.find(g.id);
    if (&g == running || !g.playable || set == has_set.end() || set->second.empty()) continue;
    auto it = tex_.find(g.id);
    if (it == tex_.end()) {
      SDL_Texture *t = nullptr;
      ArtSet art;
      if (read_art_cache(game_dir(data_dir, g.id) / "cache", g, art)) {
        if (const auto card = art.pieces.find("card"); card != art.pieces.end()) t = texture_of(r, card->second);
      } else if (const auto f = fresh_.find(g.id); f != fresh_.end()) {
        t = texture_of(r, f->second);
      }
      it = tex_.emplace(g.id, t).first;
    }
    out[i] = it->second;
  }
  return out;
}

bool CardArt::poll(const std::filesystem::path &data_dir, const GameDesc *running,
                   const std::map<std::string, std::string> &has_set, bool may_start) {
  if (cutting_) {
    // The game being cut has started: its own start cuts its art (and keeps it), so this one stops.
    if (cutting_ == running) {
      job_.cancel();
      if (reading_.valid()) reading_.wait();
      reading_ = {};
      cutting_ = nullptr;
      return false;
    }
    if (reading_.valid()) {
      if (reading_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
      std::optional<ibara::Roms> roms = reading_.get();
      if (!roms) {
        problem_ = "the ROM set kept for " + std::string(cutting_->title_en) + " did not read, so its card has no art";
        cutting_ = nullptr;
        return false;
      }
      job_.start(*cutting_, *roms, game_dir(data_dir, cutting_->id) / "cache");
      return false;
    }
    if (!job_.done()) return false;
    ArtSet set = job_.take();
    if (!job_.problem().empty()) problem_ = job_.problem();
    const auto card = set.pieces.find("card");
    if (card != set.pieces.end()) fresh_[cutting_->id] = card->second;
    // Its card reads its art again (from the cache the cut wrote, else from what was cut).
    if (const auto it = tex_.find(cutting_->id); it != tex_.end()) {
      if (it->second) SDL_DestroyTexture(it->second);
      tex_.erase(it);
    }
    cutting_ = nullptr;
    return card != set.pieces.end();
  }
  if (!may_start) return false;
  // The first ready card that looked for its art and found none.
  for (const GameDesc &g : games()) {
    const auto set = has_set.find(g.id);
    const auto tex = tex_.find(g.id);
    if (&g == running || !g.playable || g.art.pieces.empty() || set == has_set.end() || set->second.empty() ||
        tex == tex_.end() || tex->second || tried_.count(g.id))
      continue;
    tried_.insert(g.id);
    cutting_ = &g;
    const std::filesystem::path path = path_from_utf8(set->second);
    reading_ = std::async(std::launch::async, [path, &g] { return read_roms(path, g); });
    return false;
  }
  return false;
}

}  // namespace rg
