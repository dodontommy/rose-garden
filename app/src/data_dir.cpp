#include "data_dir.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#include "utf8.h"

namespace rg {

std::filesystem::path default_data_dir() {
  if (const char *env = SDL_getenv("RECOMPLAUNCHER_DATA"); env && *env) return path_from_utf8(env);
#ifdef _WIN32
  if (const char *appdata = SDL_getenv("APPDATA"); appdata && *appdata)
    return path_from_utf8(appdata) / "RoseGarden";
#endif
  if (char *pref = SDL_GetPrefPath(nullptr, "RoseGarden")) {
    std::filesystem::path p = path_from_utf8(pref);
    SDL_free(pref);
    return p;
  }
  return std::filesystem::path("RoseGarden-data");
}

std::filesystem::path eeprom_path(const std::filesystem::path &data_dir) { return data_dir / "saves" / "eeprom.nv"; }

std::optional<Eeprom> load_eeprom(const std::filesystem::path &data_dir, std::string &warning) {
  const std::filesystem::path path = eeprom_path(data_dir);
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!in.eof() && in.fail()) {
    warning = "cannot read " + path_to_utf8(path) + "; starting with a fresh EEPROM";
    return std::nullopt;
  }
  if (bytes.size() != 2 * ibara::Machine::kEepromWords) {
    warning = path_to_utf8(path) + " is " + std::to_string(bytes.size()) +
              " bytes, not 512; starting with a fresh EEPROM";
    return std::nullopt;
  }
  Eeprom e{};
  for (size_t i = 0; i < e.size(); ++i)
    e[i] = static_cast<uint16_t>(static_cast<unsigned char>(bytes[2 * i]) |
                                 (static_cast<unsigned char>(bytes[2 * i + 1]) << 8));
  return e;
}

std::string save_eeprom(const std::filesystem::path &data_dir, const Eeprom &eeprom) {
  const std::filesystem::path path = eeprom_path(data_dir);
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) return "cannot make the folder " + path_to_utf8(path.parent_path()) + ": " + ec.message();
  char bytes[2 * ibara::Machine::kEepromWords];
  for (size_t i = 0; i < eeprom.size(); ++i) {
    bytes[2 * i] = static_cast<char>(eeprom[i] & 0xff);
    bytes[2 * i + 1] = static_cast<char>(eeprom[i] >> 8);
  }
  std::filesystem::path temp = path;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(bytes, sizeof bytes);
    out.close();
    if (!out) return "cannot write " + path_to_utf8(temp);
  }
  std::filesystem::rename(temp, path, ec);
  if (ec) return "cannot replace " + path_to_utf8(path) + ": " + ec.message();
  return {};
}

}  // namespace rg
