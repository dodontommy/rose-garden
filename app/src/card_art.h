// The game select's cards for the games not running (docs/spec/app.md, "Menus": each game's card carries that game's
// own art). The running game's card is drawn from its art (art.h); another game's from the art cut from that game's
// own set and kept in {data}/<game>/cache. A ready card (its set remembered) whose game's art was never cut gets it
// while the game select is shown: its set is read and its start-up run on a worker, one game at a time, exactly as
// the game's own start would (the cut is kept in its cache, so the game's start finds it).
#pragma once
#include <SDL3/SDL.h>

#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "art.h"
#include "games.h"
#include "roms.h"

namespace rg {

class CardArt {
 public:
  CardArt() = default;
  CardArt(const CardArt &) = delete;
  CardArt &operator=(const CardArt &) = delete;
  ~CardArt();

  // Before the renderer goes, and whenever a game's art may have changed (a game started: its cut may be new).
  void release();
  // Each game's card picture (games() order): null for `running` (its card is drawn from the art in use), for a game
  // with no set remembered (`has_set`) and for one with no art kept. Read from the cache once, then kept.
  std::vector<SDL_Texture *> textures(SDL_Renderer *r, const std::filesystem::path &data_dir, const GameDesc *running,
                                      const std::map<std::string, std::string> &has_set);
  // The cutting, from the main loop: begins one for a ready card with no art when `may_start` (the game select is
  // shown), stops one for `running` (its own start cuts it), takes one that finished. True when a card's art arrived.
  bool poll(const std::filesystem::path &data_dir, const GameDesc *running,
            const std::map<std::string, std::string> &has_set, bool may_start);
  // A cut under way (its set being read, or its machine running).
  bool busy() const { return cutting_ != nullptr; }
  // What the last cut that failed said, if anything.
  const std::string &problem() const { return problem_; }

 private:
  std::map<std::string, SDL_Texture *> tex_;      // by game id; null: looked for and not there
  std::map<std::string, ArtImage> fresh_;         // cut this session, for a cache that could not be written
  std::set<std::string> tried_;                   // cut once this session (or its set would not read): not again
  const GameDesc *cutting_ = nullptr;
  std::future<std::optional<ibara::Roms>> reading_;
  ArtJob job_;
  std::string problem_;
};

}  // namespace rg
