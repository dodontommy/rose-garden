// Where the program opens (docs/spec/launcher.md, "A pack of three games", and the owner's decision under it):
// started for one game (--play, as each game's tile in the launcher starts it, or --game with a set) it opens at
// that game's title menu; started with no game named it opens the game select. A --rom for a game a later release
// plays is remembered as given: its card says the set is kept, and nothing about it stops the start. One for a game
// this release plays is remembered only once it checks out.
#include <cstdio>

#include "app.h"
#include "romset.h"
#include "utf8.h"

namespace rg {
namespace {

void warn(const std::string &s) { std::fprintf(stderr, "RoseGarden: %s\n", s.c_str()); }

}  // namespace

bool App::open_named_game() {
  const GameDesc *named = opt_.play ? game_by_id(*opt_.play) : nullptr;
  bool changed = false;
  std::optional<std::filesystem::path> refused;  // a set given for a game this release plays that is not right
  const GameDesc *refused_for = nullptr;          // and that game
  for (const auto &[id, path] : opt_.roms) {
    const GameDesc *g = game_by_id(id);
    if (!g) continue;
    const std::string shown = shown_path(path);
    if (g->playable) {
      // A set for a game this release plays is remembered only once it checks out, so that a mistyped or wrong one
      // never replaces the set that works. The named game's is checked as it opens (start_game remembers it); any
      // other's here.
      if (g == named) continue;
      const RomSetResult r = read_rom_set(path, g);
      if (!r.problems.empty() || r.game != g) {
        warn("the ROM set " + shown + " given for " + g->title_en + " is not right, so it is not kept:\n" +
             (r.problems.empty() ? std::string("  it is ") + (r.game ? r.game->title_en : "another game") + "'s set\n"
                                 : describe(r.problems)));
        refused = path;
        refused_for = g;
        continue;
      }
    }
    // A set for a game a later release plays is kept as it is given: it is read when that game can be played.
    if (settings_.rom_set[id] != shown) {
      settings_.rom_set[id] = shown;
      changed = true;
    }
  }
  if (named && named->playable && settings_.last_game != named->id) {
    settings_.last_game = named->id;
    changed = true;
  }
  if (changed) save_settings_now();

  if (named) {
    // Its set: the one given with --rom, else --game's, else the one remembered.
    std::optional<std::filesystem::path> set;
    if (const auto it = opt_.roms.find(named->id); it != opt_.roms.end())
      set = it->second;
    else if (opt_.game)
      set = *opt_.game;
    else if (const auto r = settings_.rom_set.find(named->id); r != settings_.rom_set.end() && !r->second.empty())
      set = path_from_utf8(r->second);
    if (named->playable && set) return open_rom_set(*set, named);
    // A game this release cannot play yet, or one with no set: the game select, on its card, which says which.
    open_game_select(named);
    return true;
  }
  if (opt_.game) return open_rom_set(*opt_.game);
  // A set given that is not right, and no set remembered that this release can play: the screen that says what is
  // wrong with the one given (as --game's would), rather than one that asks for a set as if none had been given.
  bool playable_known = false;
  for (const auto &[id, path] : settings_.rom_set)
    if (const GameDesc *g = game_by_id(id); g && g->playable && !path.empty()) playable_known = true;
  if (refused && !playable_known) return open_rom_set(*refused, refused_for);
  open_game_select(nullptr);
  return true;
}

void App::open_game_select(const GameDesc *card) {
  // Behind the menus: the game played last, else the first that can be played with a set remembered.
  std::string remembered;
  const GameDesc *behind = nullptr;  // whose set that is: checked as that game's, its message names it
  if (const GameDesc *g = game_by_id(settings_.last_game); g && g->playable && settings_.rom_set.count(g->id)) {
    remembered = settings_.rom_set[g->id];
    behind = g;
  }
  for (const GameDesc &g : games())
    if (remembered.empty() && g.playable && settings_.rom_set.count(g.id)) {
      remembered = settings_.rom_set[g.id];
      behind = &g;
    }
  bool any_set = false;
  for (const auto &[id, path] : settings_.rom_set) any_set = any_set || (!path.empty() && game_by_id(id));

  if (!remembered.empty()) {
    if (!open_rom_set(path_from_utf8(remembered), behind)) return;  // its message says what is wrong with it
    if (!settings_.first_run_done) return;  // the first start's guide comes first; it ends on the title menu
    ui_->open(Page::kGameSelect);
  } else if (any_set) {
    // Only sets of games a later release plays: the cards, with no game behind them.
    mode_ = Mode::kMenu;
    ui_->open(Page::kGameSelect);
    if (!selftest_mode()) SDL_ShowCursor();
  } else {
    // Nothing known yet: the screen that says how to supply a set (and takes one dropped on the window).
    show_message([] { return no_rom_set_message(); });
    return;
  }
  if (card) {
    const auto all = games();
    for (size_t i = 0; i < all.size(); ++i)
      if (&all[i] == card) ui_->set_selection(Page::kGameSelect, static_cast<int>(i));
  }
  poke();
}

}  // namespace rg
