// A WAV file of 16-bit signed mono samples (docs/spec/trace-format.md, "Sound").
#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace ibara {

// Writes `samples` at `rate` Hz as a PCM WAV file. Returns false if the file cannot be written.
bool write_wav(const std::filesystem::path &path, const std::vector<int16_t> &samples, uint32_t rate);

}  // namespace ibara
