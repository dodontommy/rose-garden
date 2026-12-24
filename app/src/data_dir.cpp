#include "data_dir.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#include "file_replace.h"
#include "strings.h"
#include "utf8.h"

#if !defined(_WIN32)
#include <pwd.h>
#include <unistd.h>
#endif

namespace rg {

std::filesystem::path default_data_dir() {
  if (const char *env = SDL_getenv("RECOMPLAUNCHER_DATA"); env && *env) return path_from_utf8(env);
#ifdef _WIN32
  if (const char *appdata = SDL_getenv("APPDATA"); appdata && *appdata)
    return path_from_utf8(appdata) / "RoseGarden";
#else
  // The home folder: $HOME when it is an absolute path, else the user's own from the system's user list.
  const char *home = SDL_getenv("HOME");
  if (!home || home[0] != '/')
    if (const passwd *pw = getpwuid(getuid())) home = pw->pw_dir;
#if defined(__APPLE__)
  // macOS: ~/Library/Application Support/RoseGarden, the per-user place Apple's File System Programming Guide gives an
  // app's own files (the folder SDL_GetPrefPath names, here from HOME so the self-test can give a start its own).
  if (home && home[0] == '/') return path_from_utf8(home) / "Library" / "Application Support" / "RoseGarden";
#else
  // The XDG base directories: $XDG_DATA_HOME, which must be an absolute path (empty or relative, it is ignored, as the
  // specification says), else ~/.local/share.
  if (const char *xdg = SDL_getenv("XDG_DATA_HOME"); xdg && xdg[0] == '/') return path_from_utf8(xdg) / "RoseGarden";
  if (home && home[0] == '/') return path_from_utf8(home) / ".local" / "share" / "RoseGarden";
#endif
#endif
  if (char *pref = SDL_GetPrefPath(nullptr, "RoseGarden")) {
    std::filesystem::path p = path_from_utf8(pref);
    SDL_free(pref);
    return p;
  }
  return std::filesystem::path("RoseGarden-data");
}

std::filesystem::path program_dir() {
  const char *base = SDL_GetBasePath();
  return path_from_utf8(base ? base : "");
}

std::filesystem::path game_dir(const std::filesystem::path &data_dir, const std::string &game_id) {
  return data_dir / path_from_utf8(game_id);
}

std::string make_game_dirs(const std::filesystem::path &data_dir, const std::string &game_id) {
  const std::filesystem::path dir = game_dir(data_dir, game_id);
  for (const char *sub : {"saves", "states", "replays", "screenshots", "cache"}) {
    std::error_code ec;
    std::filesystem::create_directories(dir / sub, ec);
    if (ec) return format(tr(S::kIoCannotMakeFolder), {path_to_utf8(dir / sub), ec.message()});
  }
  return {};
}

std::filesystem::path eeprom_path(const std::filesystem::path &data_dir, const std::string &game_id) {
  return game_dir(data_dir, game_id) / "saves" / "eeprom.nv";
}

std::filesystem::path legacy_eeprom_path(const std::filesystem::path &data_dir) {
  return data_dir / "saves" / "eeprom.nv";
}

std::string carry_over_legacy_saves(const std::filesystem::path &data_dir, const std::string &game_id,
                                    std::string &error) {
  const std::filesystem::path old = legacy_eeprom_path(data_dir), now = eeprom_path(data_dir, game_id);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(old, ec)) return {};
  if (std::filesystem::exists(now, ec))
    return path_to_utf8(old) + " left as it is: " + path_to_utf8(now) + " is already there";
  std::filesystem::create_directories(now.parent_path(), ec);
  std::filesystem::rename(old, now, ec);
  if (ec) {
    // Another drive, or a locked file: copy, then remove the old one.
    std::error_code ec2;
    if (!std::filesystem::copy_file(old, now, ec2)) {
      error = "cannot move " + path_to_utf8(old) + " to " + path_to_utf8(now) + ": " + ec2.message();
      return {};
    }
    std::filesystem::remove(old, ec2);
  }
  std::filesystem::remove(old.parent_path(), ec);  // only if it is empty now
  return "moved " + path_to_utf8(old) + " to " + path_to_utf8(now);
}

std::optional<Eeprom> load_eeprom(const std::filesystem::path &path, std::string &warning) {
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!in.eof() && in.fail()) {
    warning = format(tr(S::kEepromUnreadable), {path_to_utf8(path)});
    return std::nullopt;
  }
  if (bytes.size() != 2 * ibara::Machine::kEepromWords) {
    warning = path_to_utf8(path) + " is " + std::to_string(bytes.size()) + " bytes, not 512; starting with a fresh EEPROM";
    return std::nullopt;
  }
  Eeprom e{};
  for (size_t i = 0; i < e.size(); ++i)
    e[i] = static_cast<uint16_t>(static_cast<unsigned char>(bytes[2 * i]) |
                                 (static_cast<unsigned char>(bytes[2 * i + 1]) << 8));
  return e;
}

std::string save_eeprom(const std::filesystem::path &path, const Eeprom &eeprom) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) return format(tr(S::kIoCannotMakeFolder), {path_to_utf8(path.parent_path()), ec.message()});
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
    if (!out) return format(tr(S::kIoCannotWrite), {path_to_utf8(temp)});
  }
  replace_file(temp, path, ec);
  if (ec) return format(tr(S::kIoCannotReplace), {path_to_utf8(path), ec.message()});
  return {};
}

}  // namespace rg
