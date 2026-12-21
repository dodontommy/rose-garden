#include "roms.h"

#include <cstdio>
#include <string_view>
#include <utility>

namespace ibara {
namespace {

std::vector<uint8_t> read_exact(const std::filesystem::path &dir, std::string_view file, size_t size) {
  const std::string name_text(file);
  const char *name = name_text.c_str();
  const std::filesystem::path path = dir / name_text;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec))
    throw RomError(std::string("ROM file ") + name + " is missing from " + dir.string());
  const auto actual = std::filesystem::file_size(path, ec);
  if (ec) throw RomError(std::string("cannot read the size of ROM file ") + name);
  if (actual != size)
    throw RomError(std::string("ROM file ") + name + " is " + std::to_string(actual) + " bytes, expected " +
                   std::to_string(size));
  std::vector<uint8_t> data(size);
  std::FILE *f = nullptr;
#ifdef _WIN32
  if (_wfopen_s(&f, path.c_str(), L"rb") != 0) f = nullptr;
#else
  f = std::fopen(path.c_str(), "rb");
#endif
  if (!f) throw RomError(std::string("cannot open ROM file ") + name);
  const size_t got = std::fread(data.data(), 1, size, f);
  std::fclose(f);
  if (got != size) throw RomError(std::string("cannot read ROM file ") + name);
  return data;
}

void check_size(const std::vector<uint8_t> &data, std::string_view name, size_t size) {
  if (data.size() != size)
    throw RomError("ROM file " + std::string(name) + " is " + std::to_string(data.size()) + " bytes, expected " +
                   std::to_string(size));
}

}  // namespace

Roms Roms::load(const std::filesystem::path &dir, const Game &game) {
  std::vector<uint8_t> u4 = read_exact(dir, game.program_file, kProgramSize);
  std::vector<uint8_t> u2 = read_exact(dir, game.nand_file, kNandSize);
  std::vector<uint8_t> u23 = read_exact(dir, game.sound_files[0], kSoundHalf);
  std::vector<uint8_t> u24 = read_exact(dir, game.sound_files[1], kSoundHalf);
  return from_files(std::move(u4), std::move(u2), std::move(u23), u24, game);
}

Roms Roms::from_files(std::vector<uint8_t> u4, std::vector<uint8_t> u2, std::vector<uint8_t> u23,
                      const std::vector<uint8_t> &u24, const Game &game) {
  check_size(u4, game.program_file, kProgramSize);
  check_size(u2, game.nand_file, kNandSize);
  check_size(u23, game.sound_files[0], kSoundHalf);
  check_size(u24, game.sound_files[1], kSoundHalf);
  Roms r;
  r.game = &game;
  r.program = std::move(u4);
  // MAME loads it with ROM_LOAD16_WORD_SWAP: swap each byte pair to get the big-endian program.
  for (size_t i = 0; i + 1 < r.program.size(); i += 2) std::swap(r.program[i], r.program[i + 1]);
  r.nand = std::move(u2);
  // u23 then u24 into one 8 MB region, each with ROM_LOAD16_WORD_SWAP like u4 (MAME's ROM_STARTs for these games).
  r.sound = std::move(u23);
  r.sound.insert(r.sound.end(), u24.begin(), u24.end());
  for (size_t i = 0; i + 1 < r.sound.size(); i += 2) std::swap(r.sound[i], r.sound[i + 1]);
  return r;
}

}  // namespace ibara
