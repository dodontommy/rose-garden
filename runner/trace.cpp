#include "trace.h"

namespace ibara {

TraceWriter::TraceWriter(const std::filesystem::path &path) {
#ifdef _WIN32
  if (_wfopen_s(&file_, path.c_str(), L"wb") != 0) file_ = nullptr;
#else
  file_ = std::fopen(path.c_str(), "wb");
#endif
  if (file_ && std::fputs("# ibara-trace 1\n", file_) < 0) failed_ = true;
}

TraceWriter::~TraceWriter() {
  if (file_) std::fclose(file_);
}

void TraceWriter::frame(uint64_t n, uint32_t ram, uint32_t fb) {
  if (!file_) return;
  if (std::fprintf(file_, "F %llu %08x %08x\n", static_cast<unsigned long long>(n), static_cast<unsigned>(ram),
                   static_cast<unsigned>(fb)) < 0)
    failed_ = true;
}

bool TraceWriter::finish() {
  if (!file_) return false;
  if (std::fputs("# end\n", file_) < 0) failed_ = true;
  if (std::fclose(file_) != 0) failed_ = true;
  file_ = nullptr;
  return !failed_;
}

}  // namespace ibara
