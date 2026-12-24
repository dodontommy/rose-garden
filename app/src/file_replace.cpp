#include "file_replace.h"

#include <algorithm>
#include <thread>

#ifdef _WIN32
#include <mutex>
#include <set>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rg {

#ifdef _WIN32
namespace {

// The files a rename over was still refused when kReplaceWait ran out: a later save of the same file tries once and
// does not wait again (a save repeated on the loop's thread, as the EEPROM's every 300 frames, would otherwise stall
// play for kReplaceWait each time). Forgotten when a save of it goes through. Shared by every thread that saves.
std::mutex g_given_up_lock;
std::set<std::filesystem::path> g_given_up;

bool given_up(const std::filesystem::path &to) {
  std::lock_guard<std::mutex> lock(g_given_up_lock);
  return g_given_up.count(to) != 0;
}

void set_given_up(const std::filesystem::path &to, bool on) {
  std::lock_guard<std::mutex> lock(g_given_up_lock);
  if (on)
    g_given_up.insert(to);
  else
    g_given_up.erase(to);
}

// Access denied that no other program's hold explains, which waiting does not end: a folder in the file's place, or
// the old file marked read-only.
bool refused_for_good(const std::filesystem::path &to) {
  const DWORD a = GetFileAttributesW(to.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) != 0;
}

}  // namespace
#endif

void replace_file(const std::filesystem::path &from, const std::filesystem::path &to, std::error_code &ec,
                  ReplaceTries *tries) {
  using Clock = std::chrono::steady_clock;
  const Clock::time_point start = Clock::now();
  int n = 0;
#ifdef _WIN32
  // What std::filesystem::rename does on Windows (MSVC's: MoveFileExW, replacing), with the error kept to look at.
  const bool wait = !given_up(to);
  bool waited_out = false;
  for (;;) {
    ++n;
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
      ec.clear();
      break;
    }
    const DWORD err = GetLastError();
    ec.assign(static_cast<int>(err), std::system_category());
    // Held by another program: no delete sharing on either file gives access denied (the old one) or a sharing
    // violation (the new one); a byte range locked, a lock violation. Access denied for a folder or a read-only file in
    // the way is given up on at once; other lacks of rights look like a hold and cost kReplaceWait, once (g_given_up).
    if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) break;
    if (!wait) {
      waited_out = true;  // still refused: still given up on
      break;
    }
    if (n == 1 && err == ERROR_ACCESS_DENIED && refused_for_good(to)) break;
    const auto left = kReplaceWait - std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    if (left <= std::chrono::milliseconds(0)) {
      waited_out = true;
      break;
    }
    // Short steps, so a hold that ends is noticed within one.
    std::this_thread::sleep_for(std::min(left, std::chrono::milliseconds(10)));
  }
  if (!ec && !wait) set_given_up(to, false);
  if (waited_out && wait) set_given_up(to, true);
#else
  ++n;
  std::filesystem::rename(from, to, ec);
#endif
  if (tries) {
    tries->tries = n;
    tries->seconds = std::chrono::duration<double>(Clock::now() - start).count();
  }
  if (ec) {
    std::error_code gone;
    std::filesystem::remove(from, gone);
  }
}

}  // namespace rg
