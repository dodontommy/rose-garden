#include "update.h"

#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#include "json.h"

// The version comes from one place, app/VERSION, through the build (app/CMakeLists.txt).
#ifndef ROSEGARDEN_VERSION
#error "ROSEGARDEN_VERSION is not defined: the build reads it from app/VERSION"
#endif

namespace rg {
namespace {

constexpr const char *kRepo = "dodontommy/rose-garden";

// The body of GET https://api.github.com/repos/<repo>/releases/latest, or null when it could not be had.
std::optional<std::string> fetch_latest() {
#ifdef _WIN32
  const std::string agent = std::string("RoseGarden/") + ROSEGARDEN_VERSION;
  const std::wstring wagent(agent.begin(), agent.end());
  const std::string path = std::string("/repos/") + kRepo + "/releases/latest";
  const std::wstring wpath(path.begin(), path.end());
  std::optional<std::string> out;
  HINTERNET session = WinHttpOpen(wagent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return out;
  WinHttpSetTimeouts(session, 5000, 5000, 5000, 8000);
  HINTERNET connect = WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", wpath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                              : nullptr;
  // No cookies, no credentials: the request carries the User-Agent and what HTTP itself needs.
  if (request) {
    DWORD no_cookies = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &no_cookies, sizeof no_cookies);
  }
  if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      WinHttpReceiveResponse(request, nullptr)) {
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status == 200) {
      std::string body;
      for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
        std::vector<char> buf(avail);
        DWORD got = 0;
        if (!WinHttpReadData(request, buf.data(), avail, &got) || got == 0) break;
        body.append(buf.data(), got);
        if (body.size() > (1u << 20)) break;  // a release's answer is a few kilobytes
      }
      out = body;
    }
  }
  if (request) WinHttpCloseHandle(request);
  if (connect) WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  return out;
#else
  // libcurl, loaded at run time from the system (the program links nothing for it): libcurl.so.4 on SteamOS and most
  // systems, libcurl-gnutls.so.4 on a stock Ubuntu desktop, macOS's own in /usr/lib. The same names, option numbers
  // and way as the achievements library's (rl_ra_http.c). It does TLS with the system's certificates; without libcurl
  // nothing is asked, as when offline.
  struct Curl {
    void *(*easy_init)() = nullptr;
    int (*easy_setopt)(void *, int, ...) = nullptr;
    int (*easy_perform)(void *) = nullptr;
    int (*easy_getinfo)(void *, int, ...) = nullptr;
    void (*easy_cleanup)(void *) = nullptr;
    bool ok = false;
  };
  static const Curl curl = [] {
    Curl c;
    static const char *const names[] = {
#ifdef __APPLE__
        "/usr/lib/libcurl.4.dylib", "libcurl.4.dylib", "libcurl.dylib",
#else
        "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl-nss.so.4", "libcurl.so",
#endif
    };
    void *lib = nullptr;
    for (const char *n : names)
      if ((lib = dlopen(n, RTLD_NOW | RTLD_LOCAL)) != nullptr) break;
    if (!lib) return c;
    int (*global_init)(long) = nullptr;
    *reinterpret_cast<void **>(&global_init) = dlsym(lib, "curl_global_init");
    *reinterpret_cast<void **>(&c.easy_init) = dlsym(lib, "curl_easy_init");
    *reinterpret_cast<void **>(&c.easy_setopt) = dlsym(lib, "curl_easy_setopt");
    *reinterpret_cast<void **>(&c.easy_perform) = dlsym(lib, "curl_easy_perform");
    *reinterpret_cast<void **>(&c.easy_getinfo) = dlsym(lib, "curl_easy_getinfo");
    *reinterpret_cast<void **>(&c.easy_cleanup) = dlsym(lib, "curl_easy_cleanup");
    c.ok = global_init && c.easy_init && c.easy_setopt && c.easy_perform && c.easy_getinfo && c.easy_cleanup &&
           global_init(3 /* CURL_GLOBAL_DEFAULT */) == 0;
    return c;
  }();
  if (!curl.ok) return std::nullopt;
  // curl.h's option numbers, unchanged since they were added.
  constexpr int kWriteData = 10001, kUrl = 10002, kWriteFunction = 20011, kTimeout = 13, kUserAgent = 10018,
                kConnectTimeout = 78, kNoSignal = 99, kFollowLocation = 52, kResponseCode = 0x200002;
  struct Body {
    std::string text;
    bool too_big = false;
  } body;
  using Write = size_t (*)(char *, size_t, size_t, void *);
  const Write write = [](char *p, size_t size, size_t n, void *to) -> size_t {
    Body &b = *static_cast<Body *>(to);
    if (b.text.size() + size * n > (1u << 20)) {  // a release's answer is a few kilobytes
      b.too_big = true;
      return 0;
    }
    b.text.append(p, size * n);
    return size * n;
  };
  const std::string agent = std::string("RoseGarden/") + ROSEGARDEN_VERSION;
  const std::string url = std::string("https://api.github.com/repos/") + kRepo + "/releases/latest";
  void *h = curl.easy_init();
  if (!h) return std::nullopt;
  // No cookies (none is set up), no credentials: the request carries the User-Agent and what HTTP itself needs.
  curl.easy_setopt(h, kUrl, url.c_str());
  curl.easy_setopt(h, kUserAgent, agent.c_str());
  curl.easy_setopt(h, kNoSignal, 1L);
  curl.easy_setopt(h, kFollowLocation, 1L);  // as WinHTTP does by default
  curl.easy_setopt(h, kConnectTimeout, 5L);
  curl.easy_setopt(h, kTimeout, 15L);
  curl.easy_setopt(h, kWriteFunction, write);
  curl.easy_setopt(h, kWriteData, static_cast<void *>(&body));
  std::optional<std::string> out;
  long status = 0;
  if (curl.easy_perform(h) == 0 && curl.easy_getinfo(h, kResponseCode, &status) == 0 && status == 200 &&
      !body.too_big)
    out = std::move(body.text);
  curl.easy_cleanup(h);
  return out;
#endif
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
