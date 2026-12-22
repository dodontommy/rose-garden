// Going from one game to another on the game select (docs/spec/app.md, "The bar, and what is coming": a game-select
// level above each game's own menu). A card whose game has a set remembered but is not the one running: chosen, the
// game data panel opens over the cards with that set being checked again (a zip of the whole set takes a second or
// two, and the set may have moved or changed since); when it checks out the game that ran stops (its credit kept, its
// scores saved), the chosen one starts from it and its title menu opens. When it does not, the panel stays with each
// file's result, where another set can be chosen.
#include "app.h"
#include "utf8.h"

namespace rg {

void App::switch_game(int game) {
  const auto all = games();
  if (game < 0 || game >= static_cast<int>(all.size()) || !all[static_cast<size_t>(game)].playable) return;
  const GameDesc &g = all[static_cast<size_t>(game)];
  const auto it = settings_.rom_set.find(g.id);
  gd_ = GameData{};
  refresh_game_data(game);
  if (it == settings_.rom_set.end() || it->second.empty() || check_job_.valid()) return;  // the panel, as Game data
  check_rom_set(game, path_from_utf8(it->second), true);
  switching_ = game;
}

bool App::finish_switch(int game, bool ok) {
  if (!ok || game_ != &games()[static_cast<size_t>(game)] || !machine_) return false;
  gd_ = GameData{};
  if (settings_.last_game != game_->id) {
    settings_.last_game = game_->id;
    save_settings_now();
  }
  // Its title menu (after the guide, on a first start) on Play (not where the other game's was left), the game select
  // under it with its card selected.
  ui_->set_selection(Page::kTitle, 0);
  ui_->enter_game();
  ui_->set_selection(Page::kGameSelect, game);
  poke();
  return true;
}

bool App::tell_session() {
  // Entering a game that is not the launcher's session game: its title menu reached (by a card chosen, or by Back from
  // the game select a start opened on). Said once a run; the Records page says it whenever it applies.
  if (session_told_ || !machine_ || !game_ || mode_ != Mode::kMenu || ui_->page() != Page::kTitle) return false;
  if (!ach_.other_game(game_->id) || ach_.session_game().empty()) return false;
  const GameDesc *session = game_by_id(ach_.session_game());
  if (!session) return false;
  session_told_ = true;
  ui_->session_note(session, game_);
  return true;
}

}  // namespace rg
