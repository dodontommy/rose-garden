// Writes a picture as a PNG file: 8-bit RGB, no interlace, the image data in stored (uncompressed) deflate blocks.
#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace ibara {

// `pixels` holds `width` x `height` values row by row, 0x--RRGGBB (the top byte is ignored). Returns false if the
// file could not be written.
bool write_png(const std::filesystem::path &path, const std::vector<uint32_t> &pixels, int width, int height);

}  // namespace ibara
