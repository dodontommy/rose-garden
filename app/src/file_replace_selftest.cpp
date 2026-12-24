// The self-test of saving over a file another program holds for a moment (file_replace.h; docs/notes/findings.md,
// "Saving over a file held for a moment"): the group `file-replace`, its one step. No start of the program and no ROM
// set read: files in a folder of its own, and the save practice-ranks.txt goes through (RankFile::save).
//
// - file-replace-held: a hold as a virus scanner or the indexer takes one, the file opened from another handle without
//   delete sharing. On Windows a plain rename (the program's saves before replace_file) is refused while the old file
//   is held, and while the new one is; with replace_file the save comes through when the hold ends a tenth of a second
//   later, the old file held and then the new one, and the file then holds what was saved and nothing is left beside
//   it. The old file held for good: the save gives its error after about kReplaceWait, the old file whole, no new file
//   left; saved again while still held, the error at once (no second wait); let go, the save comes through, and a hold
//   for a moment after that is waited out again. The old file read-only: the error at once, the file whole. Elsewhere
//   an open file holds nothing back (a plain rename goes through, replace_file at its first try), and the save that
//   cannot be done is one over a folder in the file's place: its error at once, the folder whole, no new file; the
//   folder taken away, the save comes through.
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <thread>

#include "file_replace.h"
#include "practice.h"
#include "selftest_groups.h"
#include "utf8.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace rg {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

#ifdef _WIN32
constexpr bool kHoldRefuses = true;  // an open file without delete sharing stops a rename over it, or of it
#else
constexpr bool kHoldRefuses = false;
#endif
constexpr milliseconds kMoment{100};  // how long a passing hold lasts

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

std::string read_text(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string("(none)");
}

bool write_text(const std::filesystem::path &p, const std::string &text) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return static_cast<bool>(out);
}

bool is_there(const std::filesystem::path &p) {
  std::error_code ec;
  return std::filesystem::exists(p, ec);
}

// Another program's hold on a file, as a virus scanner or the indexer takes one: open for reading, others let read and
// write but not delete (or rename). Elsewhere an open descriptor, which is all such a program has there.
class Hold {
 public:
  explicit Hold(const std::filesystem::path &p) {
#ifdef _WIN32
    h_ = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                     FILE_ATTRIBUTE_NORMAL, nullptr);
    ok_ = h_ != INVALID_HANDLE_VALUE;
#else
    fd_ = ::open(p.c_str(), O_RDONLY);
    ok_ = fd_ >= 0;
#endif
  }
  Hold(const Hold &) = delete;
  Hold &operator=(const Hold &) = delete;
  ~Hold() {
    if (ender_.joinable()) ender_.join();
    release();
  }
  bool ok() const { return ok_; }
  // Ends the hold from a thread of its own `after` from now.
  void end_after(milliseconds after) {
    ender_ = std::thread([this, after] {
      std::this_thread::sleep_for(after);
      release();
    });
  }
  void wait_end() {
    if (ender_.joinable()) ender_.join();
  }

 private:
  void release() {
#ifdef _WIN32
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
#else
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
#endif
  }
#ifdef _WIN32
  HANDLE h_ = INVALID_HANDLE_VALUE;
#else
  int fd_ = -1;
#endif
  bool ok_ = false;
  std::thread ender_;
};

RankFile rank_file(const char *replay, int stage, uint32_t rank) {
  RankFile f;
  f.put(replay, {{stage, false, rank}});
  return f;
}

std::string text_of(const RankFile &f, const std::filesystem::path &scratch) {
  std::error_code ec;
  std::filesystem::remove(scratch, ec);
  if (!f.save(scratch).empty()) return "(not written)";
  const std::string t = read_text(scratch);
  std::filesystem::remove(scratch, ec);
  return t;
}

std::string ms(double seconds) { return std::to_string(static_cast<long>(seconds * 1000 + 0.5)) + " ms"; }

void file_replace_held(SelftestLog &log, const std::filesystem::path &dir) {
  std::string w;  // the first thing wrong
  std::string note;
  const auto wrong = [&w](const std::string &what) {
    if (w.empty()) w = what;
  };
  const std::filesystem::path file = dir / "practice-ranks.txt";
  std::filesystem::path temp = file;
  temp += ".new";  // the name RankFile::save writes beside it
  const RankFile a = rank_file("a.toml", 1, 0x0A0000), b = rank_file("b.toml", 2, 0x0B0000),
                 c = rank_file("c.toml", 3, 0x0C0000);
  const std::filesystem::path scratch = dir / "scratch.txt";
  const std::string ta = text_of(a, scratch), tb = text_of(b, scratch), tc = text_of(c, scratch);
  std::error_code ec;

  // Today's fault: a plain rename, the old file held, then the new one.
  if (const std::string e = a.save(file); !e.empty()) wrong("the first save failed: " + e);
  std::string refused[2];
  for (int which = 0; which < 2 && w.empty(); ++which) {
    if (!write_text(temp, tb)) wrong("the new file could not be written");
    {
      Hold h(which == 0 ? file : temp);
      if (!h.ok()) wrong(std::string("the ") + (which == 0 ? "old" : "new") + " file could not be held");
      std::filesystem::rename(temp, file, ec);
      refused[which] = ec ? ec.message() : "";
      if (kHoldRefuses && !ec)
        wrong(std::string("a plain rename went through with the ") + (which == 0 ? "old" : "new") + " file held");
      if (!kHoldRefuses && ec) wrong("a plain rename failed with a file open: " + ec.message());
      if (read_text(file) != (ec ? ta : tb))
        wrong("the file holds neither the old text nor the new after a plain rename");
    }  // the hold ends
    std::filesystem::remove(temp, ec);
    if (w.empty() && !a.save(file).empty()) wrong("the save after the plain rename failed");
  }
  if (kHoldRefuses)
    note += "a plain rename refused with the old file held (\"" + refused[0] + "\") and with the new one (\"" +
            refused[1] + "\"); ";
  else
    note += "a plain rename goes through with either file open here; ";

  // The save, the old file held for a moment.
  if (w.empty()) {
    Hold h(file);
    if (!h.ok()) wrong("the old file could not be held");
    h.end_after(kMoment);
    const Clock::time_point t0 = Clock::now();
    const std::string e = b.save(file);
    const double took = since(t0);
    h.wait_end();
    if (!e.empty())
      wrong("the save with the old file held for " + ms(kMoment.count() / 1000.0) + " failed: " + e);
    else if (read_text(file) != tb)
      wrong("the save with the old file held came through but the file does not hold it");
    else if (is_there(temp))
      wrong("the save with the old file held left " + path_to_utf8(temp.filename()) + " behind");
    else if (kHoldRefuses && took < 0.05)
      wrong("the save with the old file held came through at once (" + ms(took) + "): it was not held");
    note += "RankFile::save with the old file held " + ms(kMoment.count() / 1000.0) + " came through in " + ms(took) +
            "; ";
  }

  // replace_file, the new file held for a moment.
  if (w.empty()) {
    if (!write_text(temp, tc)) wrong("the new file could not be written");
    Hold h(temp);
    if (!h.ok()) wrong("the new file could not be held");
    h.end_after(kMoment);
    ReplaceTries t;
    replace_file(temp, file, ec, &t);
    h.wait_end();
    if (ec)
      wrong("replace_file with the new file held for a moment failed: " + ec.message());
    else if (read_text(file) != tc)
      wrong("replace_file with the new file held came through but the file does not hold it");
    else if (is_there(temp))
      wrong("replace_file with the new file held left it behind");
    else if (kHoldRefuses ? t.tries < 2 : t.tries != 1)
      wrong("replace_file with the new file held took " + std::to_string(t.tries) + " tries");
    note += "replace_file with the new file held came through at try " + std::to_string(t.tries) + " after " +
            ms(t.seconds) + "; ";
  }

  // Nothing held by the step: through, in one try unless this PC's own scanner looks at the new file meanwhile (told,
  // not held against it: that is the very hold replace_file is for).
  if (w.empty()) {
    if (!write_text(temp, tb)) wrong("the new file could not be written");
    ReplaceTries t;
    replace_file(temp, file, ec, &t);
    if (ec || read_text(file) != tb || is_there(temp))
      wrong("replace_file with nothing held did not come through" + (ec ? ": " + ec.message() : std::string()));
    note += "with nothing held, through at try " + std::to_string(t.tries) + "; ";
  }

  // Held for good: the error, the old file whole, nothing left beside it.
  if (w.empty()) {
#ifdef _WIN32
    const std::filesystem::path target = file;
    const std::string old_text = tb;
    auto hold = std::make_unique<Hold>(target);
    if (!hold->ok()) wrong("the old file could not be held");
    const auto old_whole = [&] { return read_text(target) == old_text; };
    const auto let_go = [&] { hold.reset(); };
#else
    // Nothing holds a file here: a folder in the file's place is a save that cannot be done.
    const std::filesystem::path target = dir / "folder-in-the-way";
    std::filesystem::create_directories(target, ec);
    const std::filesystem::path inside = target / "kept.txt";
    if (!write_text(inside, ta)) wrong("the folder in the way could not be made");
    const auto old_whole = [&] { return std::filesystem::is_directory(target, ec) && read_text(inside) == ta; };
    const auto let_go = [&] { std::filesystem::remove_all(target, ec); };
#endif
    std::filesystem::path left = target;
    left += ".new";
    const auto failed_whole = [&](const char *which, const std::string &e) {
      if (e.empty())
        wrong(std::string("the ") + which + " save that cannot be done came through");
      else if (!old_whole())
        wrong(std::string("the ") + which + " save that failed did not leave the old file whole");
      else if (is_there(left))
        wrong(std::string("the ") + which + " save that failed left " + path_to_utf8(left.filename()) + " behind");
    };
    Clock::time_point t0 = Clock::now();
    const std::string e = a.save(target);
    const double took = since(t0);
    const double least = kHoldRefuses ? kReplaceWait.count() / 1000.0 * 0.9 : 0.0;
    failed_whole("first", e);
    if (w.empty() && (took < least || took > 1.5)) wrong("the save that cannot be done gave up after " + ms(took));
    // Again, still held: at once, not another kReplaceWait (a save repeated on the loop's thread would stall play).
    t0 = Clock::now();
    const std::string e2 = a.save(target);
    const double took2 = since(t0);
    failed_whole("second", e2);
    if (w.empty() && took2 > 0.25) wrong("the second save that cannot be done waited " + ms(took2) + " again");
    note += std::string(kHoldRefuses ? "the old file held for good: " : "a folder in the file's place: ") +
            "the save gave up after " + ms(took) + " (\"" + e + "\"), the old " + (kHoldRefuses ? "file" : "folder") +
            " whole, nothing left beside it; again at once, in " + ms(took2);
    // Let go: the save comes through, and a later hold for a moment is waited out again.
    let_go();
    if (w.empty()) {
      if (const std::string e3 = c.save(target); !e3.empty() || read_text(target) != tc)
        wrong("the save once the hold ended did not come through" + (e3.empty() ? std::string() : ": " + e3));
    }
    if (w.empty()) {
      Hold h(target);
      if (!h.ok()) wrong("the file could not be held again");
      h.end_after(kMoment);
      t0 = Clock::now();
      const std::string e4 = b.save(target);
      const double took4 = since(t0);
      h.wait_end();
      if (!e4.empty() || read_text(target) != tb)
        wrong("the save held for a moment after one gave up did not come through" +
              (e4.empty() ? std::string() : ": " + e4));
      else if (kHoldRefuses && took4 < 0.05)
        wrong("the save held for a moment after one gave up did not wait (" + ms(took4) + ")");
      note += "; let go, the save comes through, and one held for a moment then waits again (" + ms(took4) + ")";
    }
  }

#ifdef _WIN32
  // The old file read-only: access denied that no hold explains, given up on at once.
  if (w.empty()) {
    std::filesystem::permissions(file, std::filesystem::perms::all, std::filesystem::perm_options::remove, ec);
    std::filesystem::path left = file;
    left += ".new";
    const Clock::time_point t0 = Clock::now();
    const std::string e = c.save(file);
    const double took = since(t0);
    if (e.empty())
      wrong("the save over a read-only file came through");
    else if (read_text(file) != tb || is_there(left))
      wrong("the save over a read-only file did not leave it whole, or left the new file");
    else if (took > 0.25)
      wrong("the save over a read-only file waited " + ms(took));
    note += "; over a read-only file it fails at once (" + ms(took) + ", \"" + e + "\")";
    std::filesystem::permissions(file, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ec);
  }
#endif
  log.steps.push_back({"file-replace-held", w.empty(), "", w.empty() ? note : "WRONG: " + w + " (" + note + ")"});
}

[[maybe_unused]] const bool kGroup = selftest_group("file-replace", 30, [](SelftestRun &r) {
  file_replace_held(r.log, r.fresh("selftest-file-replace"));
});

}  // namespace
}  // namespace rg
