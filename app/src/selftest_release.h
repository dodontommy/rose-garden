// What the self-test's packaging and release files share (selftest_packaging.cpp, selftest_release.cpp).
#pragma once
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace rg::release_parts {

// The environment variable that makes a start the release's own (start 7, release-zip-contents).
inline constexpr const char *kChildVar = "ROSEGARDEN_SELFTEST_RELEASE";

inline std::string read_text(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

inline std::string listed(const std::vector<std::string> &v, size_t most = 8) {
  std::string out;
  for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? "; " : "") + v[i];
  if (v.size() > most) out += "; and " + std::to_string(v.size() - most) + " more";
  return out;
}

}  // namespace rg::release_parts
