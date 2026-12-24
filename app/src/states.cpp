#include "states.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "data_dir.h"
#include "file_replace.h"
#include "miniz.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

// The file: this magic and format number, then the head as `key = value` lines, the picture, the recording and the
// machine, each a length and its bytes (the last three deflated, with their size before).
constexpr char kMagic[8] = {'R', 'G', 'S', 'T', 'A', 'T', 'E', '\0'};
constexpr uint32_t kFormat = 1;
constexpr int kPicW = 240, kPicH = 320;

void put32(std::string &out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xff);
}

bool get32(std::istream &in, uint32_t &v) {
  unsigned char b[4];
  if (!in.read(reinterpret_cast<char *>(b), 4)) return false;
  v = uint32_t{b[0]} | (uint32_t{b[1]} << 8) | (uint32_t{b[2]} << 16) | (uint32_t{b[3]} << 24);
  return true;
}

bool deflate(const void *data, size_t size, std::string &out) {
  if (size > 0xF0000000u) return false;
  mz_ulong len = mz_compressBound(static_cast<mz_ulong>(size));
  out.resize(len);
  if (mz_compress2(reinterpret_cast<unsigned char *>(out.data()), &len, static_cast<const unsigned char *>(data),
                   static_cast<mz_ulong>(size), MZ_BEST_SPEED) != MZ_OK)
    return false;
  out.resize(len);
  return true;
}

bool inflate(const std::string &z, void *data, size_t size) {
  mz_ulong len = static_cast<mz_ulong>(size);
  return mz_uncompress(static_cast<unsigned char *>(data), &len, reinterpret_cast<const unsigned char *>(z.data()),
                       static_cast<mz_ulong>(z.size())) == MZ_OK &&
         len == size;
}

// A deflated block: its size, its deflated size, the bytes.
bool read_block(std::istream &in, std::string &z, uint32_t &raw_size) {
  uint32_t zlen = 0;
  if (!get32(in, raw_size) || !get32(in, zlen) || zlen > 0x7fffffffu) return false;
  z.resize(zlen);
  return static_cast<bool>(in.read(z.data(), zlen));
}

std::string head_text(const StateHead &h) {
  std::ostringstream o;
  o << "game = " << h.game << "\nsaved = " << h.saved << "\nstage = " << h.stage << "\nscore = " << h.score
    << "\nframe = " << h.frame << "\ncasual = " << (h.casual ? "true" : "false") << "\n";
  if (!h.gadgets.empty()) o << "gadgets = " << h.gadgets << "\n";
  return o.str();
}

void parse_head(const std::string &text, StateHead &h) {
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    const size_t eq = line.find(" = ");
    if (eq == std::string::npos) continue;
    const std::string k = line.substr(0, eq), v = line.substr(eq + 3);
    if (k == "game") h.game = v;
    if (k == "saved") h.saved = v;
    if (k == "stage") h.stage = v;
    if (k == "score") h.score = std::strtoll(v.c_str(), nullptr, 10);
    if (k == "frame") h.frame = std::strtoull(v.c_str(), nullptr, 10);
    if (k == "casual") h.casual = v == "true";
    if (k == "gadgets") h.gadgets = v;
  }
}

// Reads the magic, the head and the picture. Returns an error text, or an empty string.
std::string read_front(std::istream &in, StateHead &h) {
  char magic[sizeof kMagic];
  uint32_t format = 0, len = 0;
  if (!in.read(magic, sizeof magic) || std::memcmp(magic, kMagic, sizeof kMagic) != 0) return tr(S::kStateNotState);
  if (!get32(in, format) || format != kFormat) return tr(S::kStateOtherVersion);
  if (!get32(in, len) || len > 65536) return tr(S::kStateDamaged);
  std::string text(len, '\0');
  if (!in.read(text.data(), len)) return tr(S::kStateCutShort);
  parse_head(text, h);
  std::string z;
  uint32_t raw = 0;
  if (!read_block(in, z, raw) || raw != kPicW * kPicH * 4) return tr(S::kStateCutShort);
  h.picture.assign(static_cast<size_t>(kPicW) * kPicH, 0);
  if (!inflate(z, h.picture.data(), raw)) return tr(S::kStateDamaged);
  return {};
}

}  // namespace

std::filesystem::path state_file(const std::filesystem::path &data_dir, const std::string &game_id, int slot) {
  char name[32];
  std::snprintf(name, sizeof name, "slot-%02d.state", slot + 1);
  return game_dir(data_dir, game_id) / "states" / name;
}

StateHead read_state_head(const std::filesystem::path &file) {
  StateHead h;
  std::ifstream in(file, std::ios::binary);
  if (!in) return h;
  h.used = true;
  h.problem = read_front(in, h);
  if (!h.problem.empty()) h.picture.clear();
  return h;
}

std::string write_state(const std::filesystem::path &file, const StateHead &head, const std::string &recording,
                        const std::vector<uint8_t> &machine) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  if (ec) return format(tr(S::kIoCannotMakeFolder), {path_to_utf8(file.parent_path()), ec.message()});
  if (head.picture.size() != static_cast<size_t>(kPicW) * kPicH) return tr(S::kStateNoPicture);
  std::string out(kMagic, sizeof kMagic);
  put32(out, kFormat);
  const std::string text = head_text(head);
  put32(out, static_cast<uint32_t>(text.size()));
  out += text;
  auto block = [&](const void *data, size_t size) {
    std::string z;
    if (!deflate(data, size, z)) return false;
    put32(out, static_cast<uint32_t>(size));
    put32(out, static_cast<uint32_t>(z.size()));
    out += z;
    return true;
  };
  if (!block(head.picture.data(), head.picture.size() * 4) || !block(recording.data(), recording.size()) ||
      !block(machine.data(), machine.size()))
    return tr(S::kStateNotCompressed);
  std::filesystem::path temp = file;
  temp += ".new";
  {
    std::ofstream f(temp, std::ios::binary | std::ios::trunc);
    f.write(out.data(), static_cast<std::streamsize>(out.size()));
    f.close();
    if (!f) return format(tr(S::kIoCannotWrite), {path_to_utf8(temp)});
  }
  replace_file(temp, file, ec);
  if (ec) return format(tr(S::kIoCannotReplace), {path_to_utf8(file), ec.message()});
  return {};
}

std::string read_state(const std::filesystem::path &file, StateHead &head, std::string &recording,
                       std::vector<uint8_t> &machine) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return tr(S::kStateEmpty);
  head = StateHead{};
  head.used = true;
  if (std::string e = read_front(in, head); !e.empty()) return e;
  std::string z;
  uint32_t raw = 0;
  if (!read_block(in, z, raw)) return tr(S::kStateCutShort);
  recording.assign(raw, '\0');
  if (!inflate(z, recording.data(), raw)) return tr(S::kStateDamaged);
  if (!read_block(in, z, raw)) return tr(S::kStateCutShort);
  machine.assign(raw, 0);
  if (!inflate(z, machine.data(), raw)) return tr(S::kStateDamaged);
  return {};
}

void delete_state(const std::filesystem::path &file) {
  std::error_code ec;
  std::filesystem::remove(file, ec);
}

}  // namespace rg
