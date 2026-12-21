#include "state.h"

#include <algorithm>

namespace ibara {
namespace {

// Records of: a count of values written as they are, those values, a count of repeats, the repeated value. A run
// shorter than kMinRun stays among the literal values.
template <typename T>
void rle_write(StateWriter &w, const std::vector<T> &v) {
  constexpr size_t kMinRun = 16 / sizeof(T) + 2;
  const size_t n = v.size();
  w.pod(static_cast<uint64_t>(n));
  size_t lit = 0, i = 0;
  while (i < n) {
    size_t j = i + 1;
    while (j < n && v[j] == v[i]) ++j;
    if (j - i >= kMinRun || j == n) {
      const bool run = j - i >= kMinRun;
      const size_t lit_end = run ? i : j;
      w.pod(static_cast<uint32_t>(lit_end - lit));
      w.bytes(v.data() + lit, (lit_end - lit) * sizeof(T));
      w.pod(static_cast<uint32_t>(run ? j - i : 0));
      w.pod(run ? v[i] : T{});
      lit = j;
    }
    i = j;
  }
}

template <typename T>
void rle_read(StateReader &r, std::vector<T> &v) {
  if (r.get<uint64_t>() != v.size()) throw StateError("the state does not fit this machine");
  size_t at = 0;
  while (at < v.size()) {
    const auto lit = r.get<uint32_t>();
    if (lit > v.size() - at) throw StateError("the state is damaged");
    r.bytes(v.data() + at, size_t{lit} * sizeof(T));
    at += lit;
    const auto run = r.get<uint32_t>();
    const T value = r.get<T>();
    if (run > v.size() - at) throw StateError("the state is damaged");
    std::fill(v.begin() + static_cast<std::ptrdiff_t>(at), v.begin() + static_cast<std::ptrdiff_t>(at + run), value);
    at += run;
  }
}

}  // namespace

void StateWriter::rle(const std::vector<uint8_t> &v) { rle_write(*this, v); }
void StateWriter::rle(const std::vector<uint32_t> &v) { rle_write(*this, v); }
void StateReader::rle(std::vector<uint8_t> &v) { rle_read(*this, v); }
void StateReader::rle(std::vector<uint32_t> &v) { rle_read(*this, v); }

}  // namespace ibara
