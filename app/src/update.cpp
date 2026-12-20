#include "update.h"

#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#endif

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
  return std::nullopt;  // the release is for Windows; elsewhere nothing is asked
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
