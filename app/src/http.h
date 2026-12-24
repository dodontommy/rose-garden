// The program's one way of asking the internet (the update check, update.h; the replay board, board.h): one HTTPS
// request at a time on the calling thread, by the system's own means: WinHTTP on Windows, libcurl elsewhere, loaded at
// run time from the system (the program links nothing for it; without it nothing is asked, as when offline). No
// cookies and no credentials: a request carries the User-Agent ("RoseGarden/<version>"), the headers it is given and
// what HTTP itself needs. Whether redirects are followed is the caller's choice.
#pragma once
#include <atomic>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rg::http {

// An address the program may ask: https://HOST[:PORT][/PATH], the host of letters, digits, dots and dashes. With
// `allow_local_plain`, also http://127.0.0.1:PORT[/PATH] (a board run on this computer for a test, board.h), and no
// other plain HTTP. No user name or fragment; a query ("?page=3") of letters, digits and = & _ . - ~ alone.
struct Url {
  bool secure = true;
  std::string host;
  int port = 443;
  std::string path = "/";  // starts with '/'
  std::string query;       // without its '?'; empty: none
};
std::optional<Url> parse_url(std::string_view text, bool allow_local_plain = false);
std::string url_text(const Url &u);

struct Request {
  std::string method = "GET";  // GET, POST or DELETE
  std::string url;
  bool allow_local_plain = false;  // see parse_url
  std::vector<std::pair<std::string, std::string>> headers;  // names and values of printable ASCII
  std::string body;          // sent when not empty (POST)
  bool follow_redirects = false;
  int connect_seconds = 5;   // to reach the server
  int receive_seconds = 8;   // WinHTTP's wait for each part of the answer
  int total_seconds = 15;    // the whole request at most
  size_t max_answer = 1u << 20;  // a longer answer is not read (kTooBig)
  const std::atomic<bool> *cancel = nullptr;  // set: the request stops as soon as it can (kCancelled)
};

struct Response {
  enum class Outcome {
    kAnswered,     // `status` and `body` are the server's
    kOffline,      // no answer: no network, the name not found, refused, TLS failed
    kNoTransport,  // this system has no way to ask (no libcurl)
    kTimedOut,
    kTooBig,       // the answer was longer than max_answer
    kCancelled,
    kBadUrl,       // the address is not one parse_url takes
  };
  Outcome outcome = Outcome::kOffline;
  int status = 0;
  std::string body;
};

// "RoseGarden/<version>".
std::string user_agent();

// Asks, on this thread, and waits for the answer (at most about total_seconds).
Response fetch(const Request &r);

// What asks: fetch, or a stand-in (the self-test's, which answers without a network).
using Transport = std::function<Response(const Request &)>;

}  // namespace rg::http
