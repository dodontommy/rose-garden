// The one folder the program writes to (docs/spec/app.md, "--data"), and the board's EEPROM saved in it.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "machine.h"

namespace rg {

using Eeprom = std::array<uint16_t, ibara::Machine::kEepromWords>;

// The default data folder: the RECOMPLAUNCHER_DATA environment variable, else %APPDATA%/RoseGarden (on other
// systems SDL's per-user folder for the program).
std::filesystem::path default_data_dir();

// saves/eeprom.nv in the data folder: the clock chip's EEPROM (the game's settings, bookkeeping and high scores) in
// the form MAME keeps it as NVRAM (nvram/ibara/eeprom): its 256 words as 512 bytes, each word little-endian.
std::filesystem::path eeprom_path(const std::filesystem::path &data_dir);

// The saved EEPROM, if there is one. A file of the wrong size is reported in `warning` and not used.
std::optional<Eeprom> load_eeprom(const std::filesystem::path &data_dir, std::string &warning);

// Writes it (through a temporary file, so a crash cannot leave half a file). Returns an error text, or an empty
// string.
std::string save_eeprom(const std::filesystem::path &data_dir, const Eeprom &eeprom);

}  // namespace rg
