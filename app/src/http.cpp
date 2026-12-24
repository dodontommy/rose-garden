#include "http.h"

#include <chrono>
#include <cstdint>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif

#include "update.h"

namespace rg::http {
namespace {

using Clock = std::chrono::steady_clock;

bool cancelled(const Request &r) { return r.cancel && r.cancel->load(std::memory_order_relaxed); }

bool printable(std::string_view s) {
  for (const char c : s)
    if (c < 0x20 || c > 0x7e) return false;
  return true;
}

Response failed(Response::Outcome o) {
  Response out;
  out.outcome = o;
  return out;
}

#ifdef _WIN32

std::wstring wide(std::string_view ascii) { return std::wstring(ascii.begin(), ascii.end()); }

Response fetch_system(const Request &r, const Url &u) {
  const Clock::time_point until = Clock::now() + std::chrono::seconds(r.total_seconds);
  const std::wstring agent = wide(user_agent()), host = wide(u.host),
                     path = wide(u.query.empty() ? u.path : u.path + "?" + u.query), method = wide(r.method);
  Response out;
  HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return out;
  WinHttpSetTimeouts(session, r.connect_seconds * 1000, r.connect_seconds * 1000, r.connect_seconds * 1000,
                     r.receive_seconds * 1000);
  HINTERNET connect = WinHttpConnect(session, host.c_str(), static_cast<INTERNET_PORT>(u.port), 0);
  HINTERNET request = connect ? WinHttpOpenRequest(connect, method.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES, u.secure ? WINHTTP_FLAG_SECURE : 0)
                              : nullptr;
  if (request) {
    // No cookies, no credentials; redirects only where the caller follows them (WinHTTP follows them by default).
    DWORD no_cookies = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &no_cookies, sizeof no_cookies);
    if (!r.follow_redirects) {
      DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
      WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    }
  }
  std::wstring headers;
  for (const auto &[name, value] : r.headers) headers += wide(name) + L": " + wide(value) + L"\r\n";
  void *body = r.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char *>(r.body.data());
  const auto body_size = static_cast<DWORD>(r.body.size());
  const bool sent =
      request &&
      WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                         headers.empty() ? 0 : static_cast<DWORD>(headers.size()), body, body_size, body_size, 0) &&
      WinHttpReceiveResponse(request, nullptr);
  if (!sent) {
    out.outcome = GetLastError() == ERROR_WINHTTP_TIMEOUT ? Response::Outcome::kTimedOut : Response::Outcome::kOffline;
  } else {
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    out.outcome = Response::Outcome::kAnswered;
    out.status = static_cast<int>(status);
    for (;;) {
      if (cancelled(r)) {
        out = failed(Response::Outcome::kCancelled);
        break;
      }
      if (Clock::now() > until) {
        out = failed(Response::Outcome::kTimedOut);
        break;
      }
      DWORD avail = 0;
      if (!WinHttpQueryDataAvailable(request, &avail)) {
        out = failed(GetLastError() == ERROR_WINHTTP_TIMEOUT ? Response::Outcome::kTimedOut
                                                             : Response::Outcome::kOffline);
        break;
      }
      if (avail == 0) break;
      // Never more than the answer may hold: the size is checked before the memory is taken.
      if (out.body.size() + avail > r.max_answer) {
        out = failed(Response::Outcome::kTooBig);
        break;
      }
      const size_t at = out.body.size();
      out.body.resize(at + avail);
      DWORD got = 0;
      if (!WinHttpReadData(request, out.body.data() + at, avail, &got)) {
        out = failed(Response::Outcome::kOffline);
        break;
      }
      out.body.resize(at + got);
      if (got == 0) break;
    }
  }
  if (request) WinHttpCloseHandle(request);
  if (connect) WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  return out;
}

#else

// libcurl, loaded at run time from the system: libcurl.so.4 on SteamOS and most systems, libcurl-gnutls.so.4 on a
// stock Ubuntu desktop, macOS's own in /usr/lib. The same names, option numbers and way as the achievements library's
// (rl_ra_http.c). It does TLS with the system's certificates.
struct Curl {
  void *(*easy_init)() = nullptr;
  int (*easy_setopt)(void *, int, ...) = nullptr;
  int (*easy_perform)(void *) = nullptr;
  int (*easy_getinfo)(void *, int, ...) = nullptr;
  void (*easy_cleanup)(void *) = nullptr;
  void *(*slist_append)(void *, const char *) = nullptr;
  void (*slist_free_all)(void *) = nullptr;
  bool ok = false;
};

const Curl &curl() {
  static const Curl c = [] {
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
    *reinterpret_cast<void **>(&c.slist_append) = dlsym(lib, "curl_slist_append");
    *reinterpret_cast<void **>(&c.slist_free_all) = dlsym(lib, "curl_slist_free_all");
    c.ok = global_init && c.easy_init && c.easy_setopt && c.easy_perform && c.easy_getinfo && c.easy_cleanup &&
           c.slist_append && c.slist_free_all && global_init(3 /* CURL_GLOBAL_DEFAULT */) == 0;
    return c;
  }();
  return c;
}

struct Transfer {
  const Request *request = nullptr;
  std::string body;
  bool too_big = false, stopped = false;
};

size_t write_part(char *p, size_t size, size_t n, void *to) {
  Transfer &t = *static_cast<Transfer *>(to);
  // Never more than the answer may hold: the size is checked before the memory is taken.
  if (n && size > t.request->max_answer / n) {
    t.too_big = true;
    return 0;
  }
  if (t.body.size() + size * n > t.request->max_answer) {
    t.too_big = true;
    return 0;
  }
  t.body.append(p, size * n);
  return size * n;
}

int progress(void *to, int64_t, int64_t, int64_t, int64_t) {
  Transfer &t = *static_cast<Transfer *>(to);
  if (cancelled(*t.request)) {
    t.stopped = true;
    return 1;
  }
  return 0;
}

Response fetch_system(const Request &r, const Url &u) {
  const Curl &c = curl();
  if (!c.ok) return failed(Response::Outcome::kNoTransport);
  // curl.h's option numbers, unchanged since they were added.
  constexpr int kWriteData = 10001, kUrl = 10002, kPostFields = 10015, kUserAgent = 10018, kHttpHeader = 10023,
                kCustomRequest = 10036, kXferInfoData = 10057, kProtocolsStr = 10318, kWriteFunction = 20011,
                kXferInfoFunction = 20219, kTimeout = 13, kNoProgress = 43, kPost = 47, kFollowLocation = 52,
                kPostFieldSize = 60, kConnectTimeout = 78, kNoSignal = 99, kProtocols = 181,
                kResponseCode = 0x200002;
  constexpr int kOk = 0, kTimedOut = 28, kAborted = 42, kUnknownOption = 48;
  using Write = size_t (*)(char *, size_t, size_t, void *);
  using Progress = int (*)(void *, int64_t, int64_t, int64_t, int64_t);
  const Write write = write_part;
  const Progress xfer = progress;
  Transfer t;
  t.request = &r;
  const std::string agent = user_agent(), url = url_text(u);
  void *h = c.easy_init();
  if (!h) return failed(Response::Outcome::kOffline);
  void *headers = nullptr;
  // No 100-continue round trip before a body: one request, one answer.
  headers = c.slist_append(headers, "Expect:");
  for (const auto &[name, value] : r.headers) headers = c.slist_append(headers, (name + ": " + value).c_str());
  // No cookies (none is set up), no credentials: the request carries the User-Agent and what HTTP itself needs.
  c.easy_setopt(h, kUrl, url.c_str());
  if (c.easy_setopt(h, kProtocolsStr, "http,https") == kUnknownOption) c.easy_setopt(h, kProtocols, 3L);
  c.easy_setopt(h, kUserAgent, agent.c_str());
  c.easy_setopt(h, kNoSignal, 1L);
  c.easy_setopt(h, kFollowLocation, r.follow_redirects ? 1L : 0L);
  c.easy_setopt(h, kConnectTimeout, static_cast<long>(r.connect_seconds));
  c.easy_setopt(h, kTimeout, static_cast<long>(r.total_seconds));
  c.easy_setopt(h, kWriteFunction, write);
  c.easy_setopt(h, kWriteData, static_cast<void *>(&t));
  c.easy_setopt(h, kNoProgress, 0L);
  c.easy_setopt(h, kXferInfoFunction, xfer);
  c.easy_setopt(h, kXferInfoData, static_cast<void *>(&t));
  c.easy_setopt(h, kHttpHeader, headers);
  if (r.method == "POST") {
    c.easy_setopt(h, kPost, 1L);
    c.easy_setopt(h, kPostFields, r.body.c_str());
    c.easy_setopt(h, kPostFieldSize, static_cast<long>(r.body.size()));
  } else if (r.method != "GET") {
    c.easy_setopt(h, kCustomRequest, r.method.c_str());
  }
  Response out;
  const int e = c.easy_perform(h);
  long status = 0;
  if (e == kOk && c.easy_getinfo(h, kResponseCode, &status) == kOk) {
    out.outcome = Response::Outcome::kAnswered;
    out.status = static_cast<int>(status);
    out.body = std::move(t.body);
  } else if (t.stopped || e == kAborted) {
    out.outcome = Response::Outcome::kCancelled;
  } else if (t.too_big) {
    out.outcome = Response::Outcome::kTooBig;
  } else if (e == kTimedOut) {
    out.outcome = Response::Outcome::kTimedOut;
  } else {
    out.outcome = Response::Outcome::kOffline;
  }
  c.easy_cleanup(h);
  c.slist_free_all(headers);
  return out;
}

#endif

}  // namespace

std::optional<Url> parse_url(std::string_view text, bool allow_local_plain) {
  Url u;
  if (text.substr(0, 8) == "https://") {
    text.remove_prefix(8);
  } else if (text.substr(0, 7) == "http://" && allow_local_plain) {
    u.secure = false;
    text.remove_prefix(7);
  } else {
    return std::nullopt;
  }
  if (text.empty() || text.size() > 2000 || !printable(text)) return std::nullopt;
  // A query, after the path alone, of a few plain characters (the board's "?page=N").
  if (const size_t q = text.find('?'); q != std::string_view::npos) {
    const std::string_view query = text.substr(q + 1);
    if (query.empty() || text.find('/') > q) return std::nullopt;
    for (const char c : query)
      if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '=' || c == '&' ||
            c == '_' || c == '.' || c == '-' || c == '~'))
        return std::nullopt;
    u.query = std::string(query);
    text = text.substr(0, q);
  }
  for (const char c : text)
    if (c == '@' || c == '?' || c == '#' || c == '\\' || c == ' ' || c == '"' || c == '<' || c == '>')
      return std::nullopt;
  const size_t slash = text.find('/');
  std::string_view authority = text.substr(0, slash);
  u.path = slash == std::string_view::npos ? "/" : std::string(text.substr(slash));
  const size_t colon = authority.find(':');
  bool port_given = false;
  if (colon != std::string_view::npos) {
    const std::string_view port = authority.substr(colon + 1);
    if (port.empty() || port.size() > 5) return std::nullopt;
    int p = 0;
    for (const char c : port) {
      if (c < '0' || c > '9') return std::nullopt;
      p = p * 10 + (c - '0');
    }
    if (p < 1 || p > 65535) return std::nullopt;
    u.port = p;
    port_given = true;
    authority = authority.substr(0, colon);
  } else {
    u.port = u.secure ? 443 : 80;
  }
  if (authority.empty() || authority.size() > 253 || authority.front() == '.' || authority.front() == '-' ||
      authority.back() == '-')
    return std::nullopt;
  for (const char c : authority) {
    const char l = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    if (!((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '.' || l == '-')) return std::nullopt;
    u.host += l;
  }
  if (u.host.find("..") != std::string::npos) return std::nullopt;
  // Plain HTTP to this computer alone, on a port named.
  if (!u.secure && (u.host != "127.0.0.1" || !port_given)) return std::nullopt;
  return u;
}

std::string url_text(const Url &u) {
  std::string s = u.secure ? "https://" : "http://";
  s += u.host;
  if (u.port != (u.secure ? 443 : 80)) s += ":" + std::to_string(u.port);
  return s + u.path + (u.query.empty() ? "" : "?" + u.query);
}

std::string user_agent() { return std::string("RoseGarden/") + program_version(); }

Response fetch(const Request &r) {
  const std::optional<Url> u = parse_url(r.url, r.allow_local_plain);
  if (!u) return failed(Response::Outcome::kBadUrl);
  if (r.method != "GET" && r.method != "POST" && r.method != "DELETE") return failed(Response::Outcome::kBadUrl);
  for (const auto &[name, value] : r.headers)
    if (name.empty() || !printable(name) || !printable(value) || name.find(':') != std::string::npos)
      return failed(Response::Outcome::kBadUrl);
  if (cancelled(r)) return failed(Response::Outcome::kCancelled);
  return fetch_system(r, *u);
}

}  // namespace rg::http
