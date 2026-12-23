// The one folder the program writes to (docs/spec/app.md, "--data"), what each game keeps in it, and the board's
// EEPROM saved there.
//
//   {data}/settings.toml
//   {data}/<game id>/saves/eeprom.nv    the board's EEPROM: scores and operator settings
//   {data}/<game id>/saves/best-pace.txt  the best credit's score as it went (score_pace.h)
//   {data}/<game id>/states/ replays/ screenshots/
//   {data}/<game id>/cache/             what the program made from the player's own set (the menu's art)
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "machine.h"

namespace rg {

using Eeprom = std::array<uint16_t, ibara::Machine::kEepromWords>;

// The default data folder: the RECOMPLAUNCHER_DATA environment variable, else %APPDATA%/RoseGarden; on Linux
// $XDG_DATA_HOME/RoseGarden, else ~/.local/share/RoseGarden; on macOS ~/Library/Application Support/RoseGarden. Never
// beside the program (nor inside a Mac's RoseGarden.app), never the working folder.
std::filesystem::path default_data_dir();

// The program's own folder, where its files are (assets/, lang/): from the program's path (SDL_GetBasePath), never
// the working folder. On macOS, the app's RoseGarden.app/Contents/Resources (SDL's answer for an app).
std::filesystem::path program_dir();

// {data}/<game id>.
std::filesystem::path game_dir(const std::filesystem::path &data_dir, const std::string &game_id);

// Makes the game's folders. Returns an error text, or an empty string.
std::string make_game_dirs(const std::filesystem::path &data_dir, const std::string &game_id);

// Before games had folders of their own (the first versions), the EEPROM lay in {data}/saves/eeprom.nv. It is moved
// to {data}/<game id>/saves/ unless a file is there already (then the old one is left where it is). Returns what was
// done, for the log: "" when there was nothing to move.
std::string carry_over_legacy_saves(const std::filesystem::path &data_dir, const std::string &game_id,
                                    std::string &error);

// {data}/<game id>/saves/eeprom.nv: the clock chip's EEPROM (the game's settings, bookkeeping and high scores) in
// the form MAME keeps it as NVRAM (nvram/ibara/eeprom): its 256 words as 512 bytes, each word little-endian.
std::filesystem::path eeprom_path(const std::filesystem::path &data_dir, const std::string &game_id);
std::filesystem::path legacy_eeprom_path(const std::filesystem::path &data_dir);

// The EEPROM in `path`, if there is one. A file of the wrong size is reported in `warning` and not used.
std::optional<Eeprom> load_eeprom(const std::filesystem::path &path, std::string &warning);

// Writes it (through a temporary file, so a crash cannot leave half a file). Returns an error text, or an empty
// string.
std::string save_eeprom(const std::filesystem::path &path, const Eeprom &eeprom);

}  // namespace rg
