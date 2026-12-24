// SHA-256 as FIPS 180-4 gives it, the program's own (the same on every system): the release's files
// (release_check.h) and a replay's fingerprint (replay_check.h).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace rg {

void sha256(const void *data, size_t size, uint8_t out[32]);
// In lower-case hex.
std::string sha256_hex(std::string_view data);

}  // namespace rg
