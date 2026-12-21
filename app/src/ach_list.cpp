#include "ach_list.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>

#include "utf8.h"

namespace rg {
namespace {

bool whole(const json::Value &v) {
  return v.is(json::Value::Type::kNumber) && v.number >= 1 && v.number <= 4294967295.0 && std::floor(v.number) == v.number;
}

bool one_of(const std::string &s, std::initializer_list<const char *> set) {
  return std::any_of(set.begin(), set.end(), [&](const char *x) { return s == x; });
}

}  // namespace

const std::vector<std::string> &ach_icon_names() {
  static const std::vector<std::string> names = {
      "trophy", "star", "crown", "medal", "award", "flag", "done", "skull", "ghost", "swords", "sword", "shield",
      "heart", "target", "crosshair", "bomb", "flame", "bolt", "timer", "hourglass", "fast", "slow", "gem", "coins",
      "key", "unlock", "secret", "map", "compass", "mountain", "steps", "castle", "anchor", "rocket", "car",
      "controller", "puzzle", "book", "music", "fish", "leaf", "bug", "sparkles", "magic", "gift", "dice", "together",
      "build", "sun", "moon", "endless"};
  return names;
}

const std::vector<std::string> &ach_icon_colours() {
  static const std::vector<std::string> colours = {"gold", "orange", "red", "pink", "purple", "blue", "cyan", "green",
                                                   "gray"};
  return colours;
}

const AchDef *AchList::by_event(const std::string &event) const {
  for (const AchDef &a : achievements)
    if (a.event == event) return &a;
  return nullptr;
}

const BoardDef *AchList::board(uint32_t id) const {
  for (const BoardDef &b : boards)
    if (b.id == id) return &b;
  return nullptr;
}

int AchList::total_points() const {
  int n = 0;
  for (const AchDef &a : achievements) n += a.points;
  return n;
}

std::filesystem::path ach_list_file(const std::string &game_id) {
  const char *base = SDL_GetBasePath();
  return path_from_utf8(base ? base : "") / "assets" / "achievements" / (game_id + ".json");
}

AchList load_ach_list(const std::filesystem::path &file) {
  AchList out;
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    out.problem = path_to_utf8(file.filename()) + " is not beside the program";
    return out;
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::string error;
  const std::optional<json::Value> doc = json::parse(text, error);
  if (!doc || !doc->is(json::Value::Type::kObject)) {
    out.problem = path_to_utf8(file.filename()) + " is not a JSON object" + (error.empty() ? "" : ": " + error);
    return out;
  }
  out.game = doc->str("game");
  out.versions = doc->str("versions");
  if (const json::Value *list = doc->get("achievements"))
    for (const json::Value &a : list->array) {
      AchDef d;
      if (const json::Value *id = a.get("id"); id && whole(*id)) d.id = static_cast<uint32_t>(id->number);
      d.title = a.str("title");
      d.description = a.str("description");
      d.type = a.str("type");
      d.event = a.str("event");
      d.icon = a.str("icon");
      if (const json::Value *p = a.get("points"); p && p->is(json::Value::Type::kNumber)) d.points = static_cast<int>(p->number);
      if (const json::Value *b = a.get("bonus"); b && b->is(json::Value::Type::kBool)) d.bonus = b->boolean;
      out.achievements.push_back(std::move(d));
    }
  if (const json::Value *list = doc->get("leaderboards"))
    for (const json::Value &a : list->array) {
      BoardDef b;
      if (const json::Value *id = a.get("id"); id && whole(*id)) b.id = static_cast<uint32_t>(id->number);
      b.title = a.str("title");
      b.description = a.str("description");
      b.format = a.str("format");
      if (const json::Value *l = a.get("lower_is_better"); l && l->is(json::Value::Type::kBool)) b.lower_is_better = l->boolean;
      out.boards.push_back(std::move(b));
    }
  return out;
}

std::vector<std::string> ach_list_problems(const json::Value &doc) {
  using T = json::Value::Type;
  std::vector<std::string> bad;
  if (!doc.is(T::kObject)) return {"the list is not a JSON object"};
  for (const auto &[k, v] : doc.object)
    if (!one_of(k, {"format", "game", "source", "console", "copies", "versions", "voids", "achievements",
                    "leaderboards", "rich_presence"}))
      bad.push_back("unknown field `" + k + "`");
  const json::Value *format = doc.get("format");
  if (!format || !format->is(T::kNumber) || format->number != 1) bad.push_back("`format` is not 1");
  if (doc.str("game").empty()) bad.push_back("`game` is missing");
  if (doc.str("source") != "events") bad.push_back("`source` is not `events` (the program fires named events)");
  if (const json::Value *v = doc.get("versions"); v && !v->is(T::kString)) bad.push_back("`versions` is not a string");
  const json::Value *list = doc.get("achievements");
  if (!list || !list->is(T::kArray) || list->array.empty()) {
    bad.push_back("`achievements` is missing or empty");
    return bad;
  }
  std::set<double> ids;
  std::set<std::string> events, titles;
  int wins = 0;
  for (size_t i = 0; i < list->array.size(); ++i) {
    const json::Value &a = list->array[i];
    const std::string at = "achievement " + std::to_string(i + 1);
    if (!a.is(T::kObject)) {
      bad.push_back(at + " is not an object");
      continue;
    }
    for (const auto &[k, v] : a.object)
      if (!one_of(k, {"id", "title", "description", "points", "type", "event", "icon", "bonus"}))
        bad.push_back(at + ": unknown field `" + k + "`" + (k == "trigger" || k == "native" ? " (not an events list's)" : ""));
    const json::Value *id = a.get("id");
    if (!id || !whole(*id))
      bad.push_back(at + ": `id` is not a whole number from 1");
    else if (!ids.insert(id->number).second)
      bad.push_back(at + ": id " + std::to_string(static_cast<long long>(id->number)) + " is used twice");
    const json::Value *title = a.get("title");
    if (!title || !title->is(T::kString) || title->string.empty()) bad.push_back(at + ": no `title`");
    else if (!titles.insert(title->string).second) bad.push_back(at + ": the title \"" + title->string + "\" is used twice");
    const json::Value *desc = a.get("description");
    if (!desc || !desc->is(T::kString) || desc->string.empty()) bad.push_back(at + ": no `description`");
    const json::Value *points = a.get("points");
    if (!points || !points->is(T::kNumber) ||
        !(points->number == 5 || points->number == 10 || points->number == 25 || points->number == 50))
      bad.push_back(at + ": `points` is not 5, 10, 25 or 50");
    if (const json::Value *type = a.get("type")) {
      if (!type->is(T::kString) || !one_of(type->string, {"progression", "win", "missable"}))
        bad.push_back(at + ": `type` is not progression, win or missable");
      else
        wins += type->string == "win";
    }
    const json::Value *event = a.get("event");
    if (!event || !event->is(T::kString) || event->string.empty())
      bad.push_back(at + ": no `event` (an events list maps each achievement to one)");
    else if (!events.insert(event->string).second)
      bad.push_back(at + ": the event `" + event->string + "` is used twice");
    if (const json::Value *icon = a.get("icon")) {
      const std::string s = icon->is(T::kString) ? icon->string : std::string();
      const size_t colon = s.find(':');
      const std::string name = s.substr(0, colon), colour = colon == std::string::npos ? "" : s.substr(colon + 1);
      const auto &names = ach_icon_names();
      const auto &colours = ach_icon_colours();
      if (std::find(names.begin(), names.end(), name) == names.end())
        bad.push_back(at + ": `icon` \"" + s + "\" is not a built-in icon");
      else if (colon != std::string::npos && std::find(colours.begin(), colours.end(), colour) == colours.end())
        bad.push_back(at + ": `icon` \"" + s + "\" has a colour the format does not name");
    }
    if (const json::Value *b = a.get("bonus"); b && !b->is(T::kBool)) bad.push_back(at + ": `bonus` is not true or false");
  }
  if (wins == 0) bad.push_back("no achievement of type `win` (the game can never be Beaten)");
  if (const json::Value *boards = doc.get("leaderboards")) {
    if (!boards->is(T::kArray)) {
      bad.push_back("`leaderboards` is not an array");
    } else {
      std::set<double> bids;
      for (size_t i = 0; i < boards->array.size(); ++i) {
        const json::Value &b = boards->array[i];
        const std::string at = "leaderboard " + std::to_string(i + 1);
        if (!b.is(T::kObject)) {
          bad.push_back(at + " is not an object");
          continue;
        }
        for (const auto &[k, v] : b.object)
          if (!one_of(k, {"id", "title", "description", "format", "lower_is_better"}))
            bad.push_back(at + ": unknown field `" + k + "`" +
                          (one_of(k, {"mem", "start", "cancel", "submit", "value"}) ? " (a memory list's)" : ""));
        const json::Value *id = b.get("id");
        if (!id || !whole(*id))
          bad.push_back(at + ": `id` is not a whole number from 1");
        else if (!bids.insert(id->number).second)
          bad.push_back(at + ": id " + std::to_string(static_cast<long long>(id->number)) + " is used twice");
        if (b.str("title").empty()) bad.push_back(at + ": no `title`");
        if (const json::Value *d = b.get("description"); d && !d->is(T::kString))
          bad.push_back(at + ": `description` is not a string");
        if (!one_of(b.str("format"), {"score", "time", "frames", "millisecs", "seconds", "minutes", "value"}))
          bad.push_back(at + ": `format` is not one the format names");
        if (const json::Value *l = b.get("lower_is_better"); l && !l->is(T::kBool))
          bad.push_back(at + ": `lower_is_better` is not true or false");
      }
    }
  }
  return bad;
}

}  // namespace rg
