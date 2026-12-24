// A snapshot of the machine as bytes (Machine::save_state), and reading one back (Machine::load_state). The program
// the player runs keeps save states with it (app/); the headless runner only for its research aids --state-out and
// --state-in, so nothing here changes what the machine computes.
//
// The bytes are for this build of the machine: each device writes its own fields in a fixed order, and a snapshot
// starts with a version that changes whenever that order does. Large memories (work RAM, the blitter's video RAM)
// are written run-length coded, so the mostly empty video RAM costs little; the program compresses the whole.
//
// A quick state (Machine::Snapshot, for the program's run-ahead) is the same fields kept in memory, but for the large
// memories (work RAM, the cache RAM, the video RAM, the code model): those the snapshot keeps itself, copying only
// what was written since, so a snapshot and its restore take well under a millisecond.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace ibara {

// A snapshot that cannot be read: cut short, from another version or another ROM set.
struct StateError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

class StateWriter {
 public:
  // `quick`: a snapshot in memory (Machine::Snapshot): the large memories are left out.
  explicit StateWriter(std::vector<uint8_t> &out, bool quick = false) : quick(quick), out_(out) {}
  const bool quick;

  void bytes(const void *p, size_t n) {
    const auto *b = static_cast<const uint8_t *>(p);
    out_.insert(out_.end(), b, b + n);
  }
  // A value whose bytes are all it is (no pointers): written as it lies in memory.
  template <typename T>
  void pod(const T &v) {
    static_assert(std::is_trivially_copyable_v<T>);
    bytes(&v, sizeof v);
  }
  template <typename T>
  void vec(const std::vector<T> &v) {
    static_assert(std::is_trivially_copyable_v<T>);
    pod(static_cast<uint64_t>(v.size()));
    bytes(v.data(), v.size() * sizeof(T));
  }
  // Run-length coded: runs of one value, and the stretches between them as they are.
  void rle(const std::vector<uint8_t> &v);
  void rle(const std::vector<uint32_t> &v);

 private:
  std::vector<uint8_t> &out_;
};

class StateReader {
 public:
  StateReader(const uint8_t *data, size_t size, bool quick = false) : quick(quick), p_(data), end_(data + size) {}
  const bool quick;  // as StateWriter's

  void bytes(void *p, size_t n) {
    if (static_cast<size_t>(end_ - p_) < n) throw StateError("the state is cut short");
    std::memcpy(p, p_, n);
    p_ += n;
  }
  template <typename T>
  void pod(T &v) {
    static_assert(std::is_trivially_copyable_v<T>);
    bytes(&v, sizeof v);
  }
  template <typename T>
  T get() {
    T v{};
    pod(v);
    return v;
  }
  // Into a vector of the size it must have (`expect`, or any when 0).
  template <typename T>
  void vec(std::vector<T> &v, size_t expect = 0) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto n = get<uint64_t>();
    if ((expect && n != expect) || n > static_cast<uint64_t>(end_ - p_) / sizeof(T))
      throw StateError("the state does not fit this machine");
    v.resize(static_cast<size_t>(n));
    bytes(v.data(), v.size() * sizeof(T));
  }
  // Into a vector already of its size.
  void rle(std::vector<uint8_t> &v);
  void rle(std::vector<uint32_t> &v);
  bool at_end() const { return p_ == end_; }

 private:
  const uint8_t *p_, *end_;
};

}  // namespace ibara
