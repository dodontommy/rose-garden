#include "achievements.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "machine.h"
#include "replay.h"
#include "rl_achievements.h"

#ifndef ROSEGARDEN_VERSION
#define ROSEGARDEN_VERSION "0.0.0"
#endif

namespace rg {
namespace {

bool env_set(const char *name, bool zero_is_off) {
  const char *v = std::getenv(name);
  return v && *v && !(zero_is_off && v[0] == '0' && !v[1]);
}

}  // namespace

RecordsView Achievements::view(const std::string &game_id) const {
  RecordsView v;
  const AchList list = game_id == game_ ? list_ : load_ach_list(ach_list_file(game_id));
  v.has_list = !list.achievements.empty();
  v.reporting = reporting();
  const AchRecords rec = load_ach_records(ach_records_file(data_, game_id));
  for (const AchDef &a : list.achievements) {
    RecordsView::Entry e;
    e.title = a.title;
    e.description = a.description;
    const size_t colon = a.icon.find(':');
    e.colour = colon == std::string::npos ? "gold" : a.icon.substr(colon + 1);
    e.points = a.points;
    e.bonus = a.bonus;
    if (auto it = rec.earned.find(a.id); it != rec.earned.end()) {
      e.earned = shown_date(it->second);
      ++v.earned;
      v.points += a.points;
    }
    v.points_total += a.points;
    v.achievements.push_back(std::move(e));
  }
  for (const BoardDef &b : list.boards) {
    RecordsView::Board d;
    d.title = b.title;
    d.description = b.description;
    if (auto it = rec.best.find(b.id); it != rec.best.end()) d.best = it->second;
    v.boards.push_back(std::move(d));
  }
  return v;
}

Achievements::~Achievements() { close(); }

void Achievements::open(const std::filesystem::path &data) {
  data_ = data;
  // As the library decides in rl_ach_init: the launcher's pipe when RL_SESSION is set, else Test Mode when RL_ACH_TEST
  // is set (and not "0"), else nothing.
  if (env_set("RL_SESSION", false))
    mode_ = Mode::kLauncher;
  else if (env_set("RL_ACH_TEST", true))
    mode_ = Mode::kTest;
  else
    mode_ = Mode::kOff;
}

void Achievements::board(const std::string &game_id) {
  if (game_id != game_) {
    game_ = game_id;
    list_ = load_ach_list(ach_list_file(game_id));
  }
  tracker_.reset(game_id);
  happened_.clear();
  reported_.clear();
  // The library is started for the game whose list it is (the list's own `game`, the id the launcher knows), once;
  // another game with a list started later takes it over.
  if (mode_ == Mode::kOff || !tracker_.known() || list_.game.empty() || lib_game_ == list_.game) return;
  if (lib_on_) rl_ach_shutdown();
  rl_ach_set_info(list_.game.c_str(), ROSEGARDEN_VERSION);
  rl_ach_init("", nullptr, nullptr);
  lib_on_ = true;
  lib_game_ = list_.game;
}

void Achievements::forget() { tracker_.reset(game_); }

void Achievements::after_frame(const ibara::Machine &m, bool counts) {
  if (lib_on_) rl_ach_frame();
  if (!tracker_.known()) return;
  frame_.clear();
  tracker_.after_frame(m, frame_);
  for (const AchHappening &h : frame_) {
    happened_.push_back(h);
    if (counts) report(h);
  }
}

void Achievements::report(const AchHappening &h) {
  // Only to the library started for this game's list, and only what the list has: an event it maps to an
  // achievement, a leaderboard it names.
  if (!lib_on_ || lib_game_ != list_.game) return;
  const AchDef *a = h.event.empty() ? nullptr : list_.by_event(h.event);
  const BoardDef *b = h.event.empty() ? list_.board(h.board) : nullptr;
  if (!a && !b) return;
  const std::filesystem::path file = ach_records_file(data_, game_);
  AchRecords rec = load_ach_records(file);
  bool changed = false;
  if (a) {
    rl_ach_event(h.event.c_str());
    if (!rec.earned.count(a->id)) {
      rec.earned[a->id] = local_time_now();
      changed = true;
    }
  } else {
    rl_ach_lboard(b->id, h.value);
    auto it = rec.best.find(b->id);
    if (it == rec.best.end() || (b->lower_is_better ? h.value < it->second : h.value > it->second)) {
      rec.best[b->id] = h.value;
    }
    rec.last[b->id] = h.value;
    changed = true;
  }
  reported_.push_back(h);
  if (changed) {
    if (std::string e = save_ach_records(file, list_.game, rec); !e.empty()) std::fprintf(stderr, "%s\n", e.c_str());
  }
}

void Achievements::close() {
  if (!lib_on_) return;
  rl_ach_shutdown();
  lib_on_ = false;
  lib_game_.clear();
}

}  // namespace rg
