#include "run_log.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#include "log_info.h"
#include "utf8.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <psapi.h>
#else
#include <fcntl.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <link.h>
#include <ucontext.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <sys/ucontext.h>
#endif
#endif

namespace rg::runlog {
namespace {

// Room kept under the limit for the lines that end a log: the one that says it is full, a crash, the exit.
constexpr size_t kEndRoom = 8 * 1024;
// A line said this often in all (not one straight after the other) is not written again.
constexpr int kOften = 50;
constexpr size_t kMostRemembered = 4096;

// --- What a crash handler reads: plain memory, set outside it. ---

#ifdef _WIN32
HANDLE g_fd = INVALID_HANDLE_VALUE;
#else
int g_fd = -1;
#endif
std::atomic<size_t> g_bytes{0};
std::atomic<bool> g_capped{false};
char g_stage[48] = "";
std::atomic<bool> g_crashed{false};  // a crash line written: a second handler (abort after terminate) says less
// The crash line is the log's last: nothing is logged after it (not the C++ runtime's own words on stderr, which
// libstdc++'s terminate handler prints after ours has run, nor a line another thread says as the process ends).
std::atomic<bool> g_quiet{false};
// The stderr pipe's reading end, and whether its thread holds what it read and has not logged yet: a handler waits a
// moment for what was printed before the crash to be logged first.
std::atomic<intptr_t> g_tee_read{-1};
std::atomic<bool> g_tee_busy{false};

struct Module {
  uintptr_t base = 0, end = 0;
  char name[64] = "";
};
Module g_modules[256];
std::atomic<int> g_module_count{0};

// The start's moment, in the clock a handler can read.
#ifdef _WIN32
LARGE_INTEGER g_t0{}, g_freq{};
#else
timespec g_t0{};
#endif

uint64_t elapsed_ms() {
#ifdef _WIN32
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  if (g_freq.QuadPart == 0) return 0;
  return static_cast<uint64_t>((now.QuadPart - g_t0.QuadPart) * 1000 / g_freq.QuadPart);
#else
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  const int64_t ms = (now.tv_sec - g_t0.tv_sec) * 1000 + (now.tv_nsec - g_t0.tv_nsec) / 1000000;
  return ms < 0 ? 0 : static_cast<uint64_t>(ms);
#endif
}

void reset_clock() {
#ifdef _WIN32
  QueryPerformanceFrequency(&g_freq);
  QueryPerformanceCounter(&g_t0);
#else
  clock_gettime(CLOCK_MONOTONIC, &g_t0);
#endif
}

// Writes it all to the open file (nothing when none). Safe in a handler.
bool raw_write(const char *s, size_t n) {
#ifdef _WIN32
  if (g_fd == INVALID_HANDLE_VALUE) return false;
  while (n > 0) {
    DWORD wrote = 0;
    if (!WriteFile(g_fd, s, static_cast<DWORD>(n), &wrote, nullptr) || wrote == 0) return false;
    s += wrote;
    n -= wrote;
  }
#else
  if (g_fd < 0) return false;
  while (n > 0) {
    const ssize_t w = ::write(g_fd, s, n);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return false;
    s += w;
    n -= static_cast<size_t>(w);
  }
#endif
  return true;
}

// Whether something printed on stderr is not in the log yet. Safe in a handler.
bool tee_pending() {
  if (g_tee_busy.load()) return true;
#ifdef _WIN32
  // Not the pipe itself: PeekNamedPipe on it waits behind the thread's ReadFile (a pipe made for synchronous use
  // serves one call at a time), and the handler never returned.
  return false;
#else
  const intptr_t r = g_tee_read.load();
  if (r == -1) return false;
  int n = 0;
  return ioctl(static_cast<int>(r), FIONREAD, &n) == 0 && n > 0;
#endif
}

// Waits, at most 300 ms, until what was printed on stderr before a crash is in the log (seen idle twice, 1 ms apart:
// the thread may have read a line and not yet said it is busy). Safe in a handler.
void settle_stderr() {
  if (g_tee_read.load() == -1) return;
  int idle = 0;
  for (int waited = 0; waited < 300 && idle < 2; ++waited) {
    idle = tee_pending() ? 0 : idle + 1;
    if (idle >= 2) break;
#ifdef _WIN32
    Sleep(1);
#else
    timespec ms{0, 1000000};
    nanosleep(&ms, nullptr);
#endif
  }
}

// --- Text put together without the C library's formatting (a handler may not call it). ---

struct Buf {
  char s[512];
  size_t n = 0;
  void add(const char *t) {
    while (t && *t && n + 1 < sizeof s) s[n++] = *t++;
  }
  void add_uint(uint64_t v, int width = 0) {
    char d[24];
    int k = 0;
    do {
      d[k++] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v);
    for (int i = k; i < width && n + 1 < sizeof s; ++i) s[n++] = ' ';
    while (k > 0 && n + 1 < sizeof s) s[n++] = d[--k];
  }
  void add_hex(uint64_t v) {
    add("0x");
    char d[20];
    int k = 0;
    do {
      d[k++] = "0123456789abcdef"[v & 15];
      v >>= 4;
    } while (v);
    while (k > 0 && n + 1 < sizeof s) s[n++] = d[--k];
  }
  // The seconds since the start, as "   12.345", then two spaces.
  void add_time(uint64_t ms) {
    add_uint(ms / 1000, 5);
    add(".");
    const uint64_t f = ms % 1000;
    char t[4] = {static_cast<char>('0' + f / 100), static_cast<char>('0' + f / 10 % 10), static_cast<char>('0' + f % 10),
                 0};
    add(t);
    add("  ");
  }
};

// Writes one line in a handler, within the limit.
void handler_line(Buf &b) {
  if (b.n + 1 >= sizeof b.s) b.n = sizeof b.s - 2;
  b.s[b.n++] = '\n';
  if (g_bytes.load() + b.n > kLimit) return;
  if (raw_write(b.s, b.n)) g_bytes += b.n;
}

// The module `addr` lies in, as "name+0xoffset", or the address alone.
void add_place(Buf &b, uintptr_t addr) {
  const int n = g_module_count.load();
  for (int i = 0; i < n; ++i)
    if (addr >= g_modules[i].base && addr < g_modules[i].end) {
      b.add(g_modules[i].name);
      b.add("+");
      b.add_hex(addr - g_modules[i].base);
      return;
    }
  b.add_hex(addr);
  b.add(" (in no module known)");
}

void add_stage(Buf &b) {
  b.add("; the start had reached: ");
  b.add(g_stage[0] ? g_stage : "nothing yet");
}

// --- The log as the program writes it. ---

struct State {
  std::recursive_mutex mu;
  std::filesystem::path path;
  std::string problem;
  std::string last;      // the last line's text, without its time
  uint64_t repeats = 0;  // times it was said again since
  uint64_t last_at = 0;
  std::unordered_map<std::string, int> said;
  std::vector<std::string> homes;  // the home folder as it can be written, longest first
  std::vector<std::string> names;  // the user's and the computer's names
  std::string home;                // the home folder, as the system gives it
  bool private_known = false;
};

// Never destroyed: stderr's thread may still log a line as the process exits.
State &state() {
  static State *s = new State;
  return *s;
}

std::string time_text(uint64_t ms) {
  Buf b;
  b.add_time(ms);
  return std::string(b.s, b.n);
}

// "12.345"
std::string seconds_text(uint64_t ms) {
  std::string t = time_text(ms);
  t.erase(0, t.find_first_not_of(' '));
  return t.substr(0, t.size() - 2);
}

// Writes a whole line (with its time) unless that passes the limit: an ordinary line stops kEndRoom under it, with a
// line that says the log is full; a closing line (`end`) may use that room, never more.
void write_line(const std::string &text, bool end) {
  if (!is_open()) return;
  if (g_capped && !end) return;
  const std::string l = time_text(elapsed_ms()) + text + "\n";
  const size_t room = end ? kLimit : kLimit - kEndRoom;
  if (g_bytes.load() + l.size() > room) {
    if (end) return;
    g_capped = true;
    const std::string full = time_text(elapsed_ms()) +
                             "The log has reached its limit of 1 MB: nothing more is written to it but a crash or the "
                             "exit.\n";
    if (raw_write(full.data(), full.size())) g_bytes += full.size();
    return;
  }
  if (raw_write(l.data(), l.size())) g_bytes += l.size();
}

void settle_repeats(State &s) {
  if (s.repeats == 0) return;
  const std::string t = "  (the line above was said " + std::to_string(s.repeats) + " more time" +
                        (s.repeats == 1 ? "" : "s") + ", the last at " +
                        seconds_text(s.last_at) + " s)";
  s.repeats = 0;
  write_line(t, false);
}

// One line said (already scrubbed): written, or counted as said again.
void say(const std::string &text, bool end = false) {
  if (g_quiet.load()) return;  // after the crash line (and without waiting for a lock the crashing thread may hold)
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  if (!is_open()) return;
  if (!end && text == s.last) {
    ++s.repeats;
    s.last_at = elapsed_ms();
    return;
  }
  settle_repeats(s);
  s.last = text;
  if (!end) {
    int *n = nullptr;
    if (const auto it = s.said.find(text); it != s.said.end())
      n = &it->second;
    else if (s.said.size() < kMostRemembered)
      n = &s.said[text];
    if (n && ++*n > kOften) {
      if (*n == kOften + 1) write_line("  (this line has now been said " + std::to_string(kOften) +
                                           " times: it is not written again)",
                                       false);
      return;
    }
  }
  write_line(text, end);
}

// Each line of `text` said, those after the first indented.
void say_lines(const std::string &text, bool end = false) {
  size_t at = 0;
  bool first = true;
  while (at <= text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    std::string l = text.substr(at, nl - at);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty() || first) say(first ? l : (l.rfind("  ", 0) == 0 ? l : "  " + l), end);
    first = false;
    at = nl + 1;
  }
}

#ifdef _WIN32
std::string utf8(const wchar_t *w) {
  if (!w || !*w) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
  return out;
}
std::string env(const wchar_t *name) { return utf8(_wgetenv(name)); }
#else
std::string env(const char *name) {
  const char *v = std::getenv(name);
  return v ? v : "";
}
#endif

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool word_char(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// Where `what` is in `text` from `from`, ignoring the case of ASCII letters; npos if nowhere.
size_t find_nocase(const std::string &text, const std::string &what, size_t from) {
  if (what.empty() || text.size() < what.size()) return std::string::npos;
  for (size_t i = from; i + what.size() <= text.size(); ++i) {
    size_t k = 0;
    while (k < what.size() && lower(text[i + k]) == lower(what[k])) ++k;
    if (k == what.size()) return i;
  }
  return std::string::npos;
}

void learn_private(State &s) {
  if (s.private_known) return;
  s.private_known = true;
  std::vector<std::string> homes;
  auto add_home = [&](std::string h) {
    while (h.size() > 1 && (h.back() == '\\' || h.back() == '/')) h.pop_back();
    if (h.size() < 3) return;  // never "/" or "C:"
    std::string fwd = h, back = h;
    for (char &c : fwd) c = c == '\\' ? '/' : c;
    for (char &c : back) c = c == '/' ? '\\' : c;
    for (const std::string &v : {h, fwd, back})
      if (std::find(homes.begin(), homes.end(), v) == homes.end()) homes.push_back(v);
  };
  std::vector<std::string> names;
  auto add_name = [&](const std::string &n) {
    if (n.size() >= 3 && std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
  };
#ifdef _WIN32
  add_home(env(L"USERPROFILE"));
  if (const std::string drive = env(L"HOMEDRIVE"), path = env(L"HOMEPATH"); !drive.empty() && !path.empty())
    add_home(drive + path);
  // Under Wine the Unix home comes along in HOME, and is seen through the drive Z:.
  if (const std::string h = env(L"HOME"); !h.empty() && h[0] == '/') {
    add_home(h);
    add_home("Z:" + h);
  }
  wchar_t buf[512];
  DWORD n = 512;
  if (GetUserNameW(buf, &n)) add_name(utf8(buf));
  n = 512;
  if (GetComputerNameW(buf, &n)) add_name(utf8(buf));
  n = 512;
  if (GetComputerNameExW(ComputerNameDnsHostname, buf, &n)) add_name(utf8(buf));
  for (const wchar_t *v : {L"USERNAME", L"USER", L"LOGNAME", L"COMPUTERNAME", L"HOSTNAME"}) add_name(env(v));
#else
  std::string h = env("HOME");
  const passwd *pw = getpwuid(getuid());
  if (h.empty() && pw && pw->pw_dir) h = pw->pw_dir;
  add_home(h);
  if (pw && pw->pw_dir) add_home(pw->pw_dir);
  if (pw && pw->pw_name) add_name(pw->pw_name);
  for (const char *v : {"USER", "LOGNAME", "HOSTNAME"}) add_name(env(v));
  char host[256] = {};
  if (gethostname(host, sizeof host - 1) == 0) add_name(host);
#endif
#ifdef _WIN32
  s.home = env(L"USERPROFILE");
#else
  s.home = h;
#endif
  std::sort(homes.begin(), homes.end(), [](const std::string &a, const std::string &b) { return a.size() > b.size(); });
  s.homes = std::move(homes);
  s.names = std::move(names);
}

// The text with each home folder as ~ (where a path goes on from it or ends) and each name as a placeholder.
std::string scrub_with(const State &s, std::string t) {
#ifdef _WIN32
  constexpr bool kNoCase = true;
#else
  constexpr bool kNoCase = false;
#endif
  for (const std::string &h : s.homes) {
    for (size_t at = 0;;) {
      at = kNoCase ? find_nocase(t, h, at) : t.find(h, at);
      if (at == std::string::npos) break;
      const size_t after = at + h.size();
      const char next = after < t.size() ? t[after] : '\0';
      if (word_char(next) || next == '.' || next == '-') {
        at = after;
        continue;
      }
      t.replace(at, h.size(), "~");
      at += 1;
    }
  }
  for (size_t i = 0; i < s.names.size(); ++i) {
    const std::string &n = s.names[i];
    for (size_t at = 0;;) {
      at = find_nocase(t, n, at);
      if (at == std::string::npos) break;
      const size_t after = at + n.size();
      if ((at > 0 && word_char(t[at - 1])) || (after < t.size() && word_char(t[after]))) {
        at = after;
        continue;
      }
      t.replace(at, n.size(), "<name>");
      at += 6;
    }
  }
  return t;
}

// --- The crash handlers. ---

std::terminate_handler g_prev_terminate = nullptr;

void on_terminate() {
  // Not a signal handler: it may ask what the exception was.
  std::string what = "std::terminate was called";
  if (const std::exception_ptr e = std::current_exception()) {
    try {
      std::rethrow_exception(e);
    } catch (const std::exception &x) {
      what += " (an exception was not caught: " + std::string(x.what()) + ")";
    } catch (...) {
      what += " (an exception of an unknown kind was not caught)";
    }
  }
  if (!g_crashed.exchange(true)) {
    settle_stderr();
    Buf b;
    b.add_time(elapsed_ms());
    b.add("crash: ");
    // The names and the home folder were learnt as the log opened; the lock is not taken (another thread may hold it).
    const std::string shown = scrub_with(state(), what);
    b.add(shown.c_str());
    add_stage(b);
    handler_line(b);
  }
  // libstdc++'s own handler goes on to print "terminate called ..." on stderr: passed on there, not logged after this.
  g_quiet = true;
  if (g_prev_terminate)
    g_prev_terminate();
  std::abort();
}

#ifdef _WIN32
LPTOP_LEVEL_EXCEPTION_FILTER g_prev_filter = nullptr;

const char *exception_name(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "an access violation";
    case EXCEPTION_STACK_OVERFLOW: return "a stack overflow";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "a division by zero";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "an illegal instruction";
    case EXCEPTION_PRIV_INSTRUCTION: return "a privileged instruction";
    case EXCEPTION_IN_PAGE_ERROR: return "a page that could not be read in";
    case EXCEPTION_BREAKPOINT: return "a breakpoint";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "an array bound passed";
    case 0xC0000409: return "a stack buffer overrun";
    case 0xC0000374: return "a damaged heap";
    default: return "an exception";
  }
}

LONG WINAPI on_exception(EXCEPTION_POINTERS *ep) {
  const DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
  // A C++ exception nobody caught goes on to std::terminate, which says it.
  if (code != 0xE06D7363 && !g_crashed.exchange(true)) {
    if (code != EXCEPTION_STACK_OVERFLOW) settle_stderr();  // (no system calls more than needed on a full stack)
    static Buf b;  // not on a stack that may have overflowed
    b.n = 0;
    b.add_time(elapsed_ms());
    b.add("crash: unhandled exception ");
    b.add_hex(code);
    b.add(" (");
    b.add(exception_name(code));
    b.add(") at ");
    add_place(b, reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress));
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
      const ULONG_PTR how = ep->ExceptionRecord->ExceptionInformation[0];
      b.add(how == 0 ? ", reading " : how == 1 ? ", writing " : ", running ");
      b.add_hex(ep->ExceptionRecord->ExceptionInformation[1]);
    }
    add_stage(b);
    handler_line(b);
    g_quiet = true;
  }
  // The system's own handling goes on (Windows Error Reporting, or the handler there was before).
  return g_prev_filter ? g_prev_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

void on_abort_signal(int) {
  if (!g_crashed.exchange(true)) {
    settle_stderr();
    Buf b;
    b.add_time(elapsed_ms());
    b.add("crash: the program was aborted (SIGABRT)");
    add_stage(b);
    handler_line(b);
  }
  g_quiet = true;
  std::signal(SIGABRT, SIG_DFL);  // abort() goes on as it would
}
#else
const char *signal_name(int sig) {
  switch (sig) {
    case SIGSEGV: return "SIGSEGV (a bad memory access)";
    case SIGBUS: return "SIGBUS (a bad memory access)";
    case SIGFPE: return "SIGFPE (an arithmetic error)";
    case SIGILL: return "SIGILL (an illegal instruction)";
    case SIGABRT: return "SIGABRT (the program was aborted)";
    case SIGTRAP: return "SIGTRAP (a breakpoint)";
    default: return "a fatal signal";
  }
}

constexpr int kFatal[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP};
alignas(16) char g_alt_stack[64 * 1024];

void on_signal(int sig, siginfo_t *info, void *context) {
  if (!g_crashed.exchange(true) || sig != SIGABRT) {
    settle_stderr();
    Buf b;
    b.add_time(elapsed_ms());
    b.add("crash: fatal signal ");
    b.add_uint(static_cast<uint64_t>(sig));
    b.add(", ");
    b.add(signal_name(sig));
    uintptr_t pc = 0;
#if defined(__linux__) && defined(__x86_64__)
    if (context) pc = static_cast<uintptr_t>(static_cast<ucontext_t *>(context)->uc_mcontext.gregs[REG_RIP]);
#elif defined(__linux__) && defined(__aarch64__)
    if (context) pc = static_cast<uintptr_t>(static_cast<ucontext_t *>(context)->uc_mcontext.pc);
#elif defined(__APPLE__) && defined(__aarch64__)
    if (context) pc = static_cast<uintptr_t>(static_cast<ucontext_t *>(context)->uc_mcontext->__ss.__pc);
#elif defined(__APPLE__) && defined(__x86_64__)
    if (context) pc = static_cast<uintptr_t>(static_cast<ucontext_t *>(context)->uc_mcontext->__ss.__rip);
#else
    (void)context;
#endif
    if (pc) {
      b.add(", at ");
      add_place(b, pc);
    }
    if (info && (sig == SIGSEGV || sig == SIGBUS)) {
      b.add(", touching ");
      b.add_hex(reinterpret_cast<uintptr_t>(info->si_addr));
    }
    add_stage(b);
    handler_line(b);
  }
  g_quiet = true;
  // The handler was reset as it was called (SA_RESETHAND): the signal again ends the program as the system would.
  raise(sig);
}
#endif

std::string g_test_kind, g_test_key;

[[noreturn]] void crash_now(const std::string &kind) {
  if (kind == "terminate") std::terminate();
  if (kind == "exception")
    throw std::runtime_error("the self-test's exception, thrown on purpose at the stage " + g_test_key);
  // The write itself is volatile, not only the pointer: GCC drops a plain store followed by abort() (nothing can read
  // it after), so the start ended on SIGABRT without ever touching the null pointer.
  volatile int *volatile nowhere = nullptr;
  *nowhere = 42;
  std::abort();  // not reached
}

}  // namespace

// --- The open log. ---

bool is_open() {
#ifdef _WIN32
  return g_fd != INVALID_HANDLE_VALUE;
#else
  return g_fd >= 0;
#endif
}

std::filesystem::path file() {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  return is_open() ? s.path : std::filesystem::path();
}

std::string open_problem() {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  return s.problem;
}

// open()'s work, under the log's lock: nothing in it prints on stderr (whose thread takes the same lock to log a line).
static std::string open_file(const std::filesystem::path &data_dir) {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  learn_private(s);
  reset_clock();
  reset_stages();
  s.problem.clear();
  s.last.clear();
  s.repeats = 0;
  s.said.clear();
  g_bytes = 0;
  g_capped = false;
  g_crashed = false;
  g_quiet = false;
  auto fail = [&](const std::string &why) {
    s.problem = why;
    return why;
  };
  if (data_dir.empty()) return fail("no data folder is known");
  std::error_code ec;
  std::filesystem::create_directories(data_dir, ec);
  if (ec) return fail("cannot make the data folder " + scrub_with(s, path_to_utf8(data_dir)) + ": " + ec.message());
  const std::filesystem::path now = data_dir / kFileName, old = data_dir / kOldFileName;
  // The last start's log becomes the old one; the one that was, goes.
  if (std::filesystem::exists(now, ec)) {
    std::filesystem::remove(old, ec);
    std::filesystem::rename(now, old, ec);
  }
#ifdef _WIN32
  g_fd = CreateFileW(now.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS,
                     FILE_ATTRIBUTE_NORMAL, nullptr);
  if (g_fd == INVALID_HANDLE_VALUE) {
    const DWORD e = GetLastError();
    return fail("cannot write " + scrub_with(s, path_to_utf8(now)) + " (" +
                (e == ERROR_ACCESS_DENIED ? std::string("access is denied") : "Windows error " + std::to_string(e)) +
                ")");
  }
#else
  g_fd = ::open(path_to_utf8(now).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (g_fd < 0) return fail("cannot write " + scrub_with(s, path_to_utf8(now)) + ": " + std::strerror(errno));
#endif
  s.path = now;
  note_modules();
  say("Rose Garden's log. Each line begins with the seconds since the start. Attach this file to a problem report.");
  for (const std::string &l : system_lines()) say(scrub_with(s, l));
  say("data folder: " + scrub_with(s, path_to_utf8(data_dir)));
  return {};
}

std::string open(const std::filesystem::path &data_dir) {
  close();
  const std::string why = open_file(data_dir);
  if (!why.empty()) std::fprintf(stderr, "RoseGarden: no log file: %s; going on without one\n", why.c_str());
  return why;
}

void close(const std::string &last) {
  // What was printed on stderr until now goes in first.
  if (is_open()) drain_stderr();
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  if (!is_open()) return;
  settle_repeats(s);
  if (!last.empty()) say(scrub_with(s, last), true);
#ifdef _WIN32
  const HANDLE h = g_fd;
  g_fd = INVALID_HANDLE_VALUE;
  CloseHandle(h);
#else
  const int fd = g_fd;
  g_fd = -1;
  ::close(fd);
#endif
  s.path.clear();
}

void line(const std::string &text) {
  if (!is_open()) return;
  say_lines(scrub(text));
}

void end_line(const std::string &text) {
  if (!is_open()) return;
  say_lines(scrub(text), true);
}

void warn(const std::string &text) {
  std::fprintf(stderr, "RoseGarden: %s\n", text.c_str());
  line("warning: " + text);
}

void error(const std::string &text) {
  std::fprintf(stderr, "RoseGarden: %s\n", text.c_str());
  if (!is_open()) return;
  say_lines(scrub("error: " + text), true);
}

void stage(const char *key, const std::string &what) {
  {
    State &s = state();
    std::lock_guard<std::recursive_mutex> lock(s.mu);
    std::snprintf(g_stage, sizeof g_stage, "%s", key);
  }
  note_modules();
  line("start: " + what);
  if (!g_test_key.empty() && g_test_key == key) crash_now(g_test_kind);
}

std::string last_stage() {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  return g_stage;
}

void reset_stages() {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  g_stage[0] = '\0';
}

std::string scrub(const std::string &text) {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  learn_private(s);
  return scrub_with(s, text);
}

std::string shown(const std::filesystem::path &p) { return scrub(path_to_utf8(p)); }

std::vector<std::string> private_names() {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  learn_private(s);
  return s.names;
}

std::string home_folder() {
  State &s = state();
  std::lock_guard<std::recursive_mutex> lock(s.mu);
  learn_private(s);
  return s.home;
}

// --- Modules and handlers. ---

void note_modules() {
  int n = 0;
  auto keep = [&](uintptr_t base, uintptr_t end, const std::string &path) {
    if (n >= static_cast<int>(sizeof g_modules / sizeof g_modules[0]) || end <= base) return;
    // Its file's name alone: a module's folder may be under the home folder.
    const size_t cut = path.find_last_of("\\/");
    const std::string name = cut == std::string::npos ? path : path.substr(cut + 1);
    Module m;
    m.base = base;
    m.end = end;
    std::snprintf(m.name, sizeof m.name, "%s", name.empty() ? "?" : name.c_str());
    g_modules[n++] = m;
  };
  // The table is filled while the count says 0, so a handler never reads a half-made entry.
  g_module_count = 0;
#ifdef _WIN32
  HMODULE mods[256];
  DWORD need = 0;
  const HANDLE self = GetCurrentProcess();
  if (K32EnumProcessModules(self, mods, sizeof mods, &need)) {
    const DWORD count = std::min<DWORD>(need / sizeof(HMODULE), 256);
    for (DWORD i = 0; i < count; ++i) {
      MODULEINFO info{};
      wchar_t name[MAX_PATH] = L"";
      if (!K32GetModuleInformation(self, mods[i], &info, sizeof info)) continue;
      GetModuleFileNameW(mods[i], name, MAX_PATH);
      const uintptr_t base = reinterpret_cast<uintptr_t>(info.lpBaseOfDll);
      keep(base, base + info.SizeOfImage, utf8(name));
    }
  }
#elif defined(__linux__)
  struct Ctx {
    decltype(keep) *add;
    std::string exe;
  } ctx{&keep, {}};
  {
    char buf[4096];
    const ssize_t len = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (len > 0) ctx.exe.assign(buf, static_cast<size_t>(len));
  }
  dl_iterate_phdr(
      [](dl_phdr_info *info, size_t, void *data) {
        Ctx &c = *static_cast<Ctx *>(data);
        uintptr_t lo = UINTPTR_MAX, hi = 0;
        for (int i = 0; i < info->dlpi_phnum; ++i) {
          const ElfW(Phdr) &ph = info->dlpi_phdr[i];
          if (ph.p_type != PT_LOAD) continue;
          lo = std::min<uintptr_t>(lo, info->dlpi_addr + ph.p_vaddr);
          hi = std::max<uintptr_t>(hi, info->dlpi_addr + ph.p_vaddr + ph.p_memsz);
        }
        // Offsets from the load address, as addr2line reads them.
        if (hi > lo) (*c.add)(info->dlpi_addr, hi, info->dlpi_name && *info->dlpi_name ? info->dlpi_name : c.exe);
        return 0;
      },
      &ctx);
#elif defined(__APPLE__)
  // Each image dyld loaded (the program first): from its Mach-O header, where it was loaded, to the end of its __TEXT
  // segment, where its code is. Offsets from the header, as `atos -l <load address>` reads them.
  for (uint32_t i = 0, count = _dyld_image_count(); i < count; ++i) {
    const auto *h = reinterpret_cast<const mach_header_64 *>(_dyld_get_image_header(i));
    if (!h || h->magic != MH_MAGIC_64) continue;
    const intptr_t slide = _dyld_get_image_vmaddr_slide(i);
    uintptr_t end = 0;
    const auto *lc = reinterpret_cast<const load_command *>(h + 1);
    for (uint32_t k = 0; k < h->ncmds; ++k) {
      if (lc->cmd == LC_SEGMENT_64) {
        const auto *seg = reinterpret_cast<const segment_command_64 *>(lc);
        if (std::strncmp(seg->segname, SEG_TEXT, sizeof seg->segname) == 0)
          end = static_cast<uintptr_t>(static_cast<intptr_t>(seg->vmaddr + seg->vmsize) + slide);
      }
      lc = reinterpret_cast<const load_command *>(reinterpret_cast<const char *>(lc) + lc->cmdsize);
    }
    const char *name = _dyld_get_image_name(i);
    keep(reinterpret_cast<uintptr_t>(h), end, name ? name : "?");
  }
#endif
  g_module_count = n;
}

// --- stderr through a pipe, into the log. ---

namespace {

struct Tee {
  std::mutex mu;
  std::condition_variable cv;
  uint64_t asked = 0, seen = 0;  // drain marks written, and read back
  int original = -1;             // the stderr there was before, or -1 (a Windows program with none)
  bool on = false;
};

Tee &tee() {
  static Tee *t = new Tee;  // never destroyed, as state()
  return *t;
}

// The line drain_stderr() prints: not passed on, not logged.
constexpr const char *kDrainMark = "\x01rose-garden: stderr drained";

int fd_read(int fd, char *buf, unsigned n) {
#ifdef _WIN32
  return _read(fd, buf, n);
#else
  for (;;) {
    const ssize_t r = ::read(fd, buf, n);
    if (r < 0 && errno == EINTR) continue;
    return static_cast<int>(r);
  }
#endif
}

void fd_write(int fd, const char *s, size_t n) {
  while (fd >= 0 && n > 0) {
#ifdef _WIN32
    const int w = _write(fd, s, static_cast<unsigned>(n));
#else
    const ssize_t w = ::write(fd, s, n);
    if (w < 0 && errno == EINTR) continue;
#endif
    if (w <= 0) return;
    s += w;
    n -= static_cast<size_t>(w);
  }
}

// What is in the log already, or is no warning: the program's own lines (runlog::warn says them, and the indented
// lines that go on from one of several lines) and SDL's (its log function says those of a warning or worse).
bool logged_elsewhere(const std::string &l) {
  for (const char *p : {"RoseGarden:", "  ", "VERBOSE: ", "TRACE: ", "DEBUG: ", "INFO: ", "WARN: ", "WARNING: ",
                        "ERROR: ", "CRITICAL: "})
    if (l.rfind(p, 0) == 0) return true;
  return l.find_first_not_of(" \t") == std::string::npos;
}

void tee_line(Tee &t, std::string l) {
  if (!l.empty() && l.back() == '\r') l.pop_back();
  if (l == kDrainMark) {
    std::lock_guard<std::mutex> lock(t.mu);
    ++t.seen;
    t.cv.notify_all();
    return;
  }
  const std::string out = l + "\n";
  fd_write(t.original, out.data(), out.size());
  if (!logged_elsewhere(l)) line("printed on stderr: " + l);
}

void tee_loop(int from) {
  Tee &t = tee();
  std::string pending;
  char buf[4096];
  for (;;) {
    const int n = fd_read(from, buf, sizeof buf);
    if (n <= 0) break;
    g_tee_busy = true;
    pending.append(buf, static_cast<size_t>(n));
    for (size_t nl = pending.find('\n'); nl != std::string::npos; nl = pending.find('\n')) {
      tee_line(t, pending.substr(0, nl));
      pending.erase(0, nl + 1);
    }
    g_tee_busy = false;
  }
  g_tee_read = -1;
}

void drain_at_exit() { drain_stderr(); }

}  // namespace

void capture_stderr() {
  Tee &t = tee();
  if (t.on) return;
  std::fflush(stderr);
  int fds[2];
#ifdef _WIN32
  // A window program started with no stderr has a C stderr tied to no descriptor at all: it is given one first.
  // (Its descriptor is then -2: the C library's mark for none.)
  const bool had = _fileno(stderr) >= 0;
  if (!had && !std::freopen("NUL", "w", stderr)) return;
  const int target = _fileno(stderr);
  if (target < 0 || _pipe(fds, 64 * 1024, _O_BINARY | _O_NOINHERIT) != 0) return;
  t.original = had ? _dup(target) : -1;  // -1: there was no stderr to pass the lines on to
  if (_dup2(fds[1], target) != 0) {
    _close(fds[0]);
    _close(fds[1]);
    if (t.original >= 0) _close(t.original);
    t.original = -1;
    return;
  }
  if (target != 2) _dup2(fds[1], 2);  // what writes to descriptor 2 itself, too
  _close(fds[1]);
  SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(target)));
#else
  if (pipe(fds) != 0) return;
  fcntl(fds[0], F_SETFD, FD_CLOEXEC);
  t.original = fcntl(2, F_DUPFD_CLOEXEC, 3);
  if (dup2(fds[1], 2) < 0) {
    ::close(fds[0]);
    ::close(fds[1]);
    if (t.original >= 0) ::close(t.original);
    t.original = -1;
    return;
  }
  ::close(fds[1]);  // stderr (2) stays open for programs it starts, as before
#endif
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  g_tee_read = fds[0];
  t.on = true;
  std::thread(tee_loop, fds[0]).detach();
  std::atexit(drain_at_exit);
}

void drain_stderr() {
  Tee &t = tee();
  if (!t.on) return;
  std::fflush(stderr);
  uint64_t want = 0;
  {
    std::lock_guard<std::mutex> lock(t.mu);
    want = ++t.asked;
  }
  const std::string mark = std::string(kDrainMark) + "\n";
#ifdef _WIN32
  fd_write(_fileno(stderr), mark.data(), mark.size());
#else
  fd_write(fileno(stderr), mark.data(), mark.size());
#endif
  std::unique_lock<std::mutex> lock(t.mu);
  t.cv.wait_for(lock, std::chrono::milliseconds(500), [&] { return t.seen >= want; });
}

void install_crash_handlers() {
  static bool done = false;
  if (done) return;
  done = true;
  reset_clock();
  note_modules();
  g_prev_terminate = std::set_terminate(on_terminate);
#ifdef _WIN32
  g_prev_filter = SetUnhandledExceptionFilter(on_exception);
  std::signal(SIGABRT, on_abort_signal);
#else
  stack_t ss{};
  ss.ss_sp = g_alt_stack;
  ss.ss_size = sizeof g_alt_stack;
  sigaltstack(&ss, nullptr);
  for (const int sig : kFatal) {
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, nullptr);
  }
#endif
}

void arm_test_crash(const std::string &kind, const std::string &key) {
  g_test_kind = kind;
  g_test_key = key;
#ifdef _WIN32
  // No error dialog for this process, nor the C library's abort message or report: the self-test shows no window.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#else
  // No core file left behind.
  rlimit none{0, 0};
  setrlimit(RLIMIT_CORE, &none);
#endif
}

}  // namespace rg::runlog
