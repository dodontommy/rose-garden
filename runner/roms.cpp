#include "roms.h"

#include <cstdio>
#include <utility>

namespace ibara {
namespace {

// Sizes as MAME's ROM_START( ibara ) loads them (docs/notes/findings.md).
constexpr size_t kProgramSize = 0x200000;  // ibara_u4
constexpr size_t kNandSize = 0x8400000;    // u2
constexpr size_t kSoundHalf = 0x400000;    // u23, u24

std::vector<uint8_t> read_exact(const std::filesystem::path &dir, const char *name, size_t size) {
  const std::filesystem::path path = dir / name;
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

}  // namespace

Roms Roms::load(const std::filesystem::path &dir) {
  Roms r;
  r.program = read_exact(dir, "ibara_u4", kProgramSize);
  // MAME loads it with ROM_LOAD16_WORD_SWAP: swap each byte pair to get the big-endian program.
  for (size_t i = 0; i + 1 < r.program.size(); i += 2) std::swap(r.program[i], r.program[i + 1]);
  r.nand = read_exact(dir, "u2", kNandSize);
  // GUESS: u23 then u24, bytes as dumped. MAME's ROM_START( ibara ) was not read for these two files; it may load
  // them with ROM_LOAD16_WORD_SWAP like ibara_u4. Settle this from MAME's source before the sound chip reads them.
  std::vector<uint8_t> u23 = read_exact(dir, "u23", kSoundHalf);
  std::vector<uint8_t> u24 = read_exact(dir, "u24", kSoundHalf);
  r.sound = std::move(u23);
  r.sound.insert(r.sound.end(), u24.begin(), u24.end());
  return r;
}

}  // namespace ibara
