#include "wav.h"

#include <fstream>

namespace ibara {
namespace {

void put32(std::vector<char> &out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(v >> (8 * i)));
}

void put16(std::vector<char> &out, uint16_t v) {
  out.push_back(static_cast<char>(v));
  out.push_back(static_cast<char>(v >> 8));
}

}  // namespace

bool write_wav(const std::filesystem::path &path, const std::vector<int16_t> &samples, uint32_t rate) {
  const uint64_t data_bytes = uint64_t{samples.size()} * 2;
  if (data_bytes > 0xffffffffu - 36) return false;
  std::vector<char> out;
  out.reserve(44 + data_bytes);
  out.insert(out.end(), {'R', 'I', 'F', 'F'});
  put32(out, static_cast<uint32_t>(36 + data_bytes));
  out.insert(out.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
  put32(out, 16);        // fmt chunk size
  put16(out, 1);         // PCM
  put16(out, 1);         // channels
  put32(out, rate);      // samples per second
  put32(out, rate * 2);  // bytes per second
  put16(out, 2);         // bytes per sample frame
  put16(out, 16);        // bits per sample
  out.insert(out.end(), {'d', 'a', 't', 'a'});
  put32(out, static_cast<uint32_t>(data_bytes));
  for (int16_t s : samples) put16(out, static_cast<uint16_t>(s));  // little-endian
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) return false;
  file.write(out.data(), static_cast<std::streamsize>(out.size()));
  file.close();
  return static_cast<bool>(file);
}

}  // namespace ibara
