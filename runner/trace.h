// Writes an ibara-trace 1 file (docs/spec/trace-format.md).
#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>

namespace ibara {

class TraceWriter {
 public:
  // Opens `path` and writes the header. ok() is false if the file could not be opened.
  explicit TraceWriter(const std::filesystem::path &path);
  ~TraceWriter();
  TraceWriter(const TraceWriter &) = delete;
  TraceWriter &operator=(const TraceWriter &) = delete;

  bool ok() const { return file_ != nullptr && !failed_; }
  void frame(uint64_t n, uint32_t ram, uint32_t fb);
  // Writes the end marker and closes the file. Returns false if any write failed.
  bool finish();

 private:
  std::FILE *file_ = nullptr;
  bool failed_ = false;
};

}  // namespace ibara
