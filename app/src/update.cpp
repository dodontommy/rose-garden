#include "update.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <thread>
#include <vector>

#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#include "http.h"
#include "json.h"

// The version comes from one place, app/VERSION, through the build (app/CMakeLists.txt).
#ifndef ROSEGARDEN_VERSION
#error "ROSEGARDEN_VERSION is not defined: the build reads it from app/VERSION"
#endif

namespace rg {
namespace {

constexpr const char *kRepo = "dodontommy/rose-garden";

// The body of GET https://api.github.com/repos/<repo>/releases/latest, or null when it could not be had. Asked as
// it always was (http.h): redirects followed, five seconds to connect, eight for each part of the answer (WinHTTP),
// fifteen in all (libcurl), at most a megabyte (a release's answer is a few kilobytes).
std::optional<std::string> fetch_latest() {
  http::Request r;
  r.url = std::string("https://api.github.com/repos/") + kRepo + "/releases/latest";
  r.follow_redirects = true;
  r.connect_seconds = 5;
  r.receive_seconds = 8;
  r.total_seconds = 15;
  r.max_answer = 1u << 20;
  http::Response a = http::fetch(r);
  if (a.outcome != http::Response::Outcome::kAnswered || a.status != 200) return std::nullopt;
  return std::move(a.body);
}

// The JSON string value of the first "key" in `json`, unescaped for the simple cases a tag has.
std::optional<std::string> json_string(const std::string &json, const std::string &key) {
  const std::string quoted = "\"" + key + "\"";
  size_t at = json.find(quoted);
  if (at == std::string::npos) return std::nullopt;
  at = json.find(':', at + quoted.size());
  if (at == std::string::npos) return std::nullopt;
  at = json.find_first_not_of(" \t\r\n", at + 1);
  if (at == std::string::npos || json[at] != '"') return std::nullopt;
  std::string v;
  for (size_t k = at + 1; k < json.size(); ++k) {
    const char c = json[k];
    if (c == '"') return v;
    if (c == '\\' && k + 1 < json.size()) {
      v += json[++k];
      continue;
    }
    v += c;
  }
  return std::nullopt;
}

}  // namespace

const char *program_version() { return ROSEGARDEN_VERSION; }

ReleaseSystem this_release_system() {
#ifdef _WIN32
  return ReleaseSystem::kWindows;
#elif defined(__APPLE__)
  // The Mac's processor, not the program's: hw.optional.arm64 is 1 on Apple Silicon, also to an Intel program that
  // Rosetta 2 runs there (Apple, "About the Rosetta translation environment"), which is then offered the native zip.
  int arm64 = 0;
  size_t size = sizeof arm64;
  if (sysctlbyname("hw.optional.arm64", &arm64, &size, nullptr, 0) != 0) arm64 = 0;
  return arm64 ? ReleaseSystem::kMacArm64 : ReleaseSystem::kMacX64;
#else
  // An AppImage's AppRun runs with APPDIR set, by the AppImage's own runtime or by a launcher that unpacked it.
  const char *appdir = std::getenv("APPDIR");
  return appdir && *appdir ? ReleaseSystem::kLinuxAppImage : ReleaseSystem::kLinuxTarball;
#endif
}

std::string release_file_for(const std::vector<std::string> &names, ReleaseSystem system) {
  const auto ends = [](const std::string &s, const std::string &tail) {
    return s.size() > tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
  };
  const auto first = [&](const std::string &tail) -> std::string {
    for (const std::string &n : names)
      if (n.rfind("RoseGarden-", 0) == 0 && ends(n, tail)) return n;
    return {};
  };
  const std::string tar = "-linux-x86_64.tar.gz", appimage = "-linux-x86_64.AppImage";
  switch (system) {
    case ReleaseSystem::kWindows: return first("-windows-x64.zip");
    case ReleaseSystem::kLinuxTarball: {
      const std::string t = first(tar);
      return t.empty() ? first(appimage) : t;
    }
    case ReleaseSystem::kLinuxAppImage: {
      const std::string a = first(appimage);
      return a.empty() ? first(tar) : a;
    }
    case ReleaseSystem::kMacArm64: {
      const std::string m = first("-macos-arm64.zip");
      return m.empty() ? first("-macos-x64.zip") : m;
    }
    case ReleaseSystem::kMacX64: return first("-macos-x64.zip");
  }
  return {};
}

std::optional<Release> parse_release(const std::string &json) {
  std::optional<std::string> tag = json_string(json, "tag_name");
  if (!tag || tag->empty()) return std::nullopt;
  // The tag goes into a link to github.com: only what a version tag is made of.
  for (const char c : *tag)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ||
          c == '_'))
      return std::nullopt;
  Release r;
  r.version = (*tag)[0] == 'v' || (*tag)[0] == 'V' ? tag->substr(1) : *tag;
  if (r.version.empty() || r.version[0] < '0' || r.version[0] > '9') return std::nullopt;
  r.url = std::string("https://github.com/") + kRepo + "/releases/tag/" + *tag;
  // Its files: the names of the release's assets. An answer that is not JSON as a whole names none.
  std::string err;
  std::vector<std::string> names;
  if (const std::optional<json::Value> v = json::parse(json, err))
    if (const json::Value *assets = v->get("assets"); assets && assets->is(json::Value::Type::kArray))
      for (const json::Value &a : assets->array) names.push_back(a.str("name"));
  r.file = release_file_for(names, this_release_system());
  return r;
}

int compare_versions(const std::string &a, const std::string &b) {
  auto numbers = [](const std::string &s) {
    std::vector<long> out;
    size_t i = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      long n = 0;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9') n = n * 10 + (s[i++] - '0');
      out.push_back(n);
      if (i < s.size() && s[i] == '.' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9')
        ++i;
      else
        break;
    }
    return out;
  };
  const std::vector<long> x = numbers(a), y = numbers(b);
  for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
    const long p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
    if (p != q) return p < q ? -1 : 1;
  }
  return 0;
}

struct UpdateCheck::Shared {
  std::mutex m;
  bool done = false;
  std::optional<std::string> body;
};

void UpdateCheck::start() {
  auto s = std::make_shared<Shared>();
  s_ = s;
  // Detached: a request still waiting on the network when the player quits does not hold the program open.
  std::thread([s] {
    std::optional<std::string> body = fetch_latest();
    std::lock_guard<std::mutex> lock(s->m);
    s->body = std::move(body);
    s->done = true;
  }).detach();
}

bool UpdateCheck::running() const {
  if (!s_) return false;
  std::lock_guard<std::mutex> lock(s_->m);
  return !s_->done;
}

std::optional<std::optional<std::string>> UpdateCheck::take() {
  if (!s_) return std::nullopt;
  const std::shared_ptr<Shared> s = s_;
  {
    std::lock_guard<std::mutex> lock(s->m);
    if (!s->done) return std::nullopt;
  }
  s_.reset();  // taken once
  return std::optional<std::optional<std::string>>(std::in_place, std::move(s->body));
}

}  // namespace rg
