// The game's art for the menus, taken from the player's own ROM set at run time (docs/spec/app.md, "Menus"; how, in
// docs/notes/findings.md, "The menu's art"). Nothing of it is stored in the repository or the release: a private copy
// of the machine runs the game's own start-up on a worker thread, and the pieces are cut out of the blitter's video
// RAM along the game's own transparency. What was cut is kept in the player's data folder ({data}/<game>/cache), so
// the next start has it at once.
#pragma once
#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "game_type.h"
#include "games.h"
#include "roms.h"

namespace rg {

// One piece, upright, 0xAARRGGBB (alpha 0 or 255: the board's pixels are opaque or not).
struct ArtImage {
  int w = 0, h = 0;
  std::vector<uint32_t> px;
};

struct ArtSet {
  std::map<std::string, ArtImage> pieces;
  bool from_cache = false;
};

// Cuts the pieces out of a video RAM (Machine::video_ram) as `recipe` says. A piece with too few opaque pixels or
// too few colours (the game had not uploaded it) is left out and named in `missing`.
ArtSet cut_art(const std::vector<uint32_t> &vram, const ArtRecipe &recipe, std::string &missing);

// The game's picture on the game select, laid from its pieces as `recipe` says: kCardPictureW x kCardPictureH, opaque.
// Empty (no pixels) when a piece it needs is not there.
ArtImage card_picture(const ArtSet &set, const ArtRecipe &recipe);

// The art an earlier start cut for `game` and kept in `cache_dir` ({data}/<game>/cache), read without running
// anything. False when there is none (or it was made by another recipe or from another set).
bool read_art_cache(const std::filesystem::path &cache_dir, const GameDesc &game, ArtSet &out);

// The worker: started with the set's files (copied), it runs the machine to the recipe's frame and cuts the art,
// unless the cache already holds it.
class ArtJob {
 public:
  ArtJob() = default;
  ArtJob(const ArtJob &) = delete;
  ArtJob &operator=(const ArtJob &) = delete;
  ~ArtJob() { cancel(); }

  void start(const GameDesc &game, const ibara::Roms &roms, const std::filesystem::path &cache_dir);
  void cancel();
  bool running() const { return thread_.joinable() && !done_; }
  bool done() const { return done_; }
  // 0..1, how far the machine has run.
  float progress() const;
  // Once done: the art (empty if the game has no recipe or the cut failed) and what went wrong, if anything.
  ArtSet take();
  const std::string &problem() const { return problem_; }

 private:
  void run(const GameDesc &game, ibara::Roms roms, std::filesystem::path cache_dir);
  std::thread thread_;
  std::atomic<bool> done_{false}, cancel_{false};
  std::atomic<uint32_t> frame_{0};
  uint32_t total_ = 1;
  ArtSet result_;
  std::string problem_;
};

// An image as a texture that keeps its pixels sharp at whole-number scales; null when it has none.
SDL_Texture *texture_of(SDL_Renderer *r, const ArtImage &im);

// The pieces as textures, made on the render thread, plus what the menus derive from them: the sky as a backdrop
// (smoothed when scaled, not blurred: the rose and the cloud stay recognisable) and the game's lettering. A missing
// piece gives a null texture; the menus then draw without it.
class ArtTextures {
 public:
  ArtTextures() = default;
  ArtTextures(const ArtTextures &) = delete;
  ArtTextures &operator=(const ArtTextures &) = delete;
  ~ArtTextures() { release(); }
  void release();
  void make(SDL_Renderer *r, const ArtSet &set, const ArtRecipe &recipe);
  bool ok() const { return !tex_.empty(); }
  // The piece's texture and its size, or null.
  SDL_Texture *get(const std::string &name, int *w = nullptr, int *h = nullptr) const;
  // The game's picture on the game select (card_picture), or null.
  SDL_Texture *card() const { return card_; }
  // The title's sky, 240 x 240, with smoothing when it is scaled: the menus' backdrop.
  SDL_Texture *sky_soft() const { return sky_soft_; }
  // The game's own alphabets (game_type.h).
  GameType &type() { return type_; }
  const GameType &type() const { return type_; }
  // The piece's average colour, for tinting the program's own drawing to match.
  SDL_FColor average(const std::string &name) const;
  float appeared_at = 0;  // menu time when the art arrived, for its fade-in

 private:
  struct Tex {
    SDL_Texture *t = nullptr;
    int w = 0, h = 0;
    SDL_FColor avg{};
  };
  std::map<std::string, Tex> tex_;
  SDL_Texture *sky_soft_ = nullptr;
  SDL_Texture *card_ = nullptr;
  GameType type_;
};

}  // namespace rg
