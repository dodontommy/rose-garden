// records.json: what a player earned and their best scores (achievements.h).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <system_error>

#include "achievements.h"
#include "data_dir.h"
#include "file_replace.h"
#include "json.h"
#include "utf8.h"

namespace rg {

std::filesystem::path ach_records_file(const std::filesystem::path &data, const std::string &game_id) {
  return eeprom_path(data, game_id).parent_path() / "records.json";
}

AchRecords load_ach_records(const std::filesystem::path &file, std::string *problem) {
  AchRecords r;
  std::ifstream in(file, std::ios::binary);
  if (!in) return r;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::string error;
  const std::optional<json::Value> doc = json::parse(text, error);
  if (!doc || !doc->is(json::Value::Type::kObject)) {
    if (problem) *problem = path_to_utf8(file.filename()) + " is not readable: " + error;
    return r;
  }
  auto id_of = [](const std::string &k, uint32_t &id) {
    char *end = nullptr;
    const unsigned long v = std::strtoul(k.c_str(), &end, 10);
    if (k.empty() || *end || v == 0 || v > 0xffffffffUL) return false;
    id = static_cast<uint32_t>(v);
    return true;
  };
  if (const json::Value *earned = doc->get("earned"))
    for (const auto &[k, v] : earned->object)
      if (uint32_t id = 0; id_of(k, id) && v.is(json::Value::Type::kString)) r.earned[id] = v.string;
  for (auto [key, into] : {std::pair{"best", &r.best}, std::pair{"last", &r.last}})
    if (const json::Value *m = doc->get(key))
      for (const auto &[k, v] : m->object)
        if (uint32_t id = 0; id_of(k, id) && v.is(json::Value::Type::kNumber) && std::floor(v.number) == v.number)
          (*into)[id] = static_cast<int64_t>(v.number);
  return r;
}

std::string save_ach_records(const std::filesystem::path &file, const std::string &list_game, const AchRecords &r) {
  std::string out = "{\n  \"format\": 1,\n  \"game\": \"";
  for (char c : list_game)
    if (c != '"' && c != '\\' && static_cast<unsigned char>(c) >= 0x20) out += c;
  out += "\",\n  \"earned\": {";
  bool first = true;
  for (const auto &[id, day] : r.earned) {
    out += (first ? "\n    \"" : ",\n    \"") + std::to_string(id) + "\": \"";
    for (char c : day)
      if (c != '"' && c != '\\' && static_cast<unsigned char>(c) >= 0x20) out += c;
    out += "\"";
    first = false;
  }
  out += first ? "},\n" : "\n  },\n";
  for (auto [key, from] : {std::pair{"best", &r.best}, std::pair{"last", &r.last}}) {
    out += std::string("  \"") + key + "\": {";
    first = true;
    for (const auto &[id, v] : *from) {
      out += (first ? "\n    \"" : ",\n    \"") + std::to_string(id) + "\": " + std::to_string(v);
      first = false;
    }
    out += first ? "}" : "\n  }";
    out += key == std::string("best") ? ",\n" : "\n";
  }
  out += "}\n";
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  const std::filesystem::path tmp = file.parent_path() / (path_to_utf8(file.filename()) + ".new");
  {
    std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
    if (!o || !(o << out) || !o.flush()) return "cannot write " + path_to_utf8(tmp);
  }
  replace_file(tmp, file, ec);
  if (ec) return "cannot write " + path_to_utf8(file) + ": " + ec.message();
  return {};
}

}  // namespace rg
