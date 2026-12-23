#include "romset.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <memory>
#include <new>
#include <optional>

#include "crc32.h"
#include "miniz.h"
#include "run_log.h"
#include "utf8.h"

namespace rg {

std::string grouped(uint64_t n) {
  std::string digits = std::to_string(n), out;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i != 0 && (digits.size() - i) % 3 == 0) out += ',';
    out += digits[i];
  }
  return out;
}

std::string hex8(uint64_t v) {
  char b[17];
  std::snprintf(b, sizeof b, "%08llx", static_cast<unsigned long long>(v));
  return b;
}

namespace {

// Files of sets on the same board that are not games of their own here (MAME clones and revisions, cv1k.cpp), so a
// wrong set can still be named.
struct Other {
  const char *name;
  uint32_t crc;
  const char *game_en, *game_ja;
};
constexpr Other kClones[] = {
    {"ibarao_u4", 0x8e6c155d, "the older Ibara revision (MAME ibarao)", "鋳薔薇の旧版（MAME ibarao）"},
    {"ibarablka_u4", 0xa9d43839, "Ibara Kuro Black Label (MAME ibarablka)",
     "鋳薔薇 黒 ブラックレーベル（MAME ibarablka）"},
    {"ibarablka_u2", 0x33400d96, "Ibara Kuro Black Label (MAME ibarablka)",
     "鋳薔薇 黒 ブラックレーベル（MAME ibarablka）"},
};

std::string game_en(const GameDesc &g) { return std::string(g.title_en) + " (MAME " + g.mame_set + ")"; }
std::string game_ja(const GameDesc &g) { return std::string(g.title_ja) + "（MAME " + g.mame_set + "）"; }

// Every known file of another game: its name, CRC-32 and the game's name.
struct Known {
  std::string name;
  uint32_t crc;
  std::string en, ja;
};
std::vector<Known> others_of(const GameDesc &game) {
  std::vector<Known> out;
  for (const GameDesc &g : games()) {
    if (&g == &game) continue;
    for (const RomFileSpec &f : g.files) out.push_back({f.name, f.crc, game_en(g), game_ja(g)});
  }
  for (const Other &o : kClones) out.push_back({o.name, o.crc, o.game_en, o.game_ja});
  return out;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string base_name(const std::string &stored) {
  const size_t slash = stored.find_last_of("/\\");
  return lower(slash == std::string::npos ? stored : stored.substr(slash + 1));
}

// One file the set holds.
struct Entry {
  std::string base;             // file name without folders, lower case
  std::string shown;            // as stored, for messages
  uint64_t size = 0;
  std::optional<uint32_t> crc;  // known without reading it (a zip's directory)
  unsigned zip_index = 0;
  std::filesystem::path file;   // a folder's file
};

// The set's files, read from a zip or a folder.
class Source {
 public:
  virtual ~Source() = default;
  virtual const std::vector<Entry> &entries() const = 0;
  // Reads the file. Returns false with `p` filled (its kind and detail), or true with `out` filled.
  virtual bool read(const Entry &e, std::vector<uint8_t> &out, RomProblem &p) = 0;
};

class ZipSource final : public Source {
 public:
  ~ZipSource() override {
    if (open_) mz_zip_reader_end(&zip_);
  }
  bool open(const std::filesystem::path &path) {
    mz_zip_zero_struct(&zip_);
    if (!mz_zip_reader_init_file(&zip_, path_to_utf8(path).c_str(), 0)) return false;
    return list();
  }
  // A zip held in memory (one unpacked from the zip the player gave), kept for as long as this source is.
  bool open(std::vector<uint8_t> blob) {
    blob_ = std::move(blob);
    mz_zip_zero_struct(&zip_);
    if (blob_.empty() || !mz_zip_reader_init_mem(&zip_, blob_.data(), blob_.size(), 0)) return false;
    return list();
  }
  bool list() {
    open_ = true;
    const mz_uint n = mz_zip_reader_get_num_files(&zip_);
    for (mz_uint i = 0; i < n; ++i) {
      mz_zip_archive_file_stat st;
      if (!mz_zip_reader_file_stat(&zip_, i, &st) || st.m_is_directory) continue;
      Entry e;
      e.shown = st.m_filename;
      e.base = base_name(e.shown);
      e.size = st.m_uncomp_size;
      e.crc = st.m_crc32;
      e.zip_index = i;
      entries_.push_back(std::move(e));
    }
    return true;
  }
  const std::vector<Entry> &entries() const override { return entries_; }
  bool read(const Entry &e, std::vector<uint8_t> &out, RomProblem &p) override {
    out.assign(static_cast<size_t>(e.size), 0);
    // miniz inflates the file and checks it against the CRC-32 the zip stores.
    if (!mz_zip_reader_extract_to_mem(&zip_, e.zip_index, out.data(), out.size(), 0)) {
      const mz_zip_error err = mz_zip_get_last_error(&zip_);
      out.clear();
      if (err == MZ_ZIP_CRC_CHECK_FAILED || err == MZ_ZIP_DECOMPRESSION_FAILED) {
        p.kind = RomProblem::Kind::kZipDamaged;
      } else {
        p.kind = RomProblem::Kind::kUnpackFailed;
        p.detail = mz_zip_get_error_string(err);
      }
      return false;
    }
    return true;
  }

 private:
  mz_zip_archive zip_;
  bool open_ = false;
  std::vector<Entry> entries_;
  std::vector<uint8_t> blob_;
};

class FolderSource final : public Source {
 public:
  explicit FolderSource(const std::filesystem::path &dir) {
    std::error_code ec;
    // The folder itself first, then one level of subfolders (a merged set keeps a clone's files there).
    for (int depth = 0; depth < 2; ++depth) {
      std::vector<std::filesystem::path> dirs = {dir};
      if (depth == 1) {
        dirs.clear();
        for (const auto &d : std::filesystem::directory_iterator(dir, ec))
          if (d.is_directory(ec)) dirs.push_back(d.path());
      }
      for (const auto &d : dirs)
        for (const auto &f : std::filesystem::directory_iterator(d, ec)) {
          if (!f.is_regular_file(ec)) continue;
          Entry e;
          e.file = f.path();
          e.shown = path_to_utf8(std::filesystem::relative(f.path(), dir, ec));
          e.base = base_name(path_to_utf8(f.path().filename()));
          e.size = f.file_size(ec);
          entries_.push_back(std::move(e));
        }
    }
  }
  const std::vector<Entry> &entries() const override { return entries_; }
  bool read(const Entry &e, std::vector<uint8_t> &out, RomProblem &p) override {
    std::FILE *f = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&f, e.file.c_str(), L"rb") != 0) f = nullptr;
#else
    f = std::fopen(e.file.c_str(), "rb");
#endif
    if (!f) {
      p.kind = RomProblem::Kind::kOpenFailed;
      return false;
    }
    out.assign(static_cast<size_t>(e.size), 0);
    const size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    if (got != out.size()) {
      out.clear();
      p.kind = RomProblem::Kind::kReadFailed;
      return false;
    }
    return true;
  }

 private:
  std::vector<Entry> entries_;
};

// How well the set's files fit a game: a file whose CRC-32 is known (a zip) counts when it is one of the game's,
// whatever its name; a file whose CRC-32 is not known yet (a folder) counts when its name and size are.
int score(const GameDesc &g, const std::vector<Entry> &entries) {
  int n = 0;
  for (const RomFileSpec &f : g.files) {
    bool hit = false;
    for (const Entry &e : entries) {
      if (e.size != f.size) continue;
      if (e.crc ? *e.crc == f.crc : e.base == f.name) hit = true;
    }
    n += hit;
  }
  return n;
}

// Whether the set holds a file of any game this program knows (by its name, or by its CRC-32 where the zip gives it).
bool holds_set_file(const std::vector<Entry> &entries) {
  for (const GameDesc &g : games())
    for (const RomFileSpec &f : g.files)
      for (const Entry &e : entries)
        if (e.base == f.name || (e.crc && *e.crc == f.crc && e.size == f.size)) return true;
  for (const Other &o : kClones)
    for (const Entry &e : entries)
      if (e.base == o.name) return true;
  return false;
}

// A zip file by its name, but not the copy of one's details a Mac adds to a zip it makes ("__MACOSX/._x.zip").
bool is_zip_name(const std::string &stored) {
  const std::string base = base_name(stored);
  std::string path = lower(stored);
  std::replace(path.begin(), path.end(), '\\', '/');
  return base.size() > 4 && base.compare(base.size() - 4, 4, ".zip") == 0 && base.rfind("._", 0) != 0 &&
         path.rfind("__macosx/", 0) != 0 && path.find("/__macosx/") == std::string::npos;
}

// The zips in a folder, in it and in its folders at any depth (a few thousand files looked at, at most).
std::vector<Entry> folder_zips(const std::filesystem::path &dir) {
  std::vector<Entry> out;
  std::error_code ec;
  int seen = 0;
  for (auto it = std::filesystem::recursive_directory_iterator(
           dir, std::filesystem::directory_options::skip_permission_denied, ec);
       !ec && it != std::filesystem::end(it) && ++seen < 5000; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const std::string shown = path_to_utf8(std::filesystem::relative(it->path(), dir, ec));
    if (!is_zip_name(shown)) continue;
    Entry e;
    e.file = it->path();
    e.shown = shown;
    e.base = base_name(shown);
    e.size = it->file_size(ec);
    out.push_back(std::move(e));
  }
  return out;
}

// The name of a zip as the screens give it: as it is stored, with "/" between folders.
std::string zip_shown(std::string s) {
  std::replace(s.begin(), s.end(), '\\', '/');
  return s;
}

}  // namespace

namespace {

// One file of the set as the check found it, for the log: what it is against what it should be.
struct FileFact {
  std::string name;
  bool found = false;
  uint64_t size = 0, want_size = 0;
  std::optional<uint32_t> crc;
  uint32_t want_crc = 0;
  std::string result;
};

RomSetResult check_rom_set(const std::filesystem::path &path, const GameDesc *want, const RomProgress &progress,
                           std::vector<FileFact> &facts);
std::string describe_with(const RomProblem &p, const char *(*t)(S), const std::string &game);

}  // namespace

RomSetResult read_rom_set(const std::filesystem::path &path, const GameDesc *want, const RomProgress &progress) {
  // In the log: the set, each file's name, size and CRC-32 against what they should be, and the outcome. Nothing of
  // the files' contents beyond that.
  runlog::line("ROM check of " + runlog::shown(path) + (want ? std::string(" for ") + want->title_en : ""));
  std::vector<FileFact> facts;
  RomSetResult r = check_rom_set(path, want, progress, facts);
  if (!r.inner.empty()) runlog::line("ROM check: read as the zip inside it, " + r.inner);
  for (const FileFact &f : facts) {
    const std::string expected = "expected " + grouped(f.want_size) + " bytes, CRC-32 " + hex8(f.want_crc);
    if (!f.found) {
      runlog::line("ROM check: " + f.name + ": not there (" + expected + "): " + f.result);
      continue;
    }
    runlog::line("ROM check: " + f.name + ": " + grouped(f.size) + " bytes, CRC-32 " +
                 (f.crc ? hex8(*f.crc) : std::string("not read")) + " (" + expected + "): " + f.result);
  }
  std::string set_level;
  for (const RomProblem &p : r.problems) {
    bool of_file = false;
    for (const FileFact &f : facts) of_file = of_file || (f.name == p.file && p.kind != RomProblem::Kind::kSetOfOtherGame);
    if (!of_file) set_level += describe(std::vector<RomProblem>{p});
  }
  if (!set_level.empty()) runlog::line("ROM check: of the set as a whole:\n" + set_level);
  const std::string as = r.game ? std::string(r.game->title_en) + " (MAME " + r.game->mame_set + ")" : "no game";
  runlog::line(r.problems.empty() ? "ROM check: good, the set is " + as
                                  : "ROM check: refused, " + std::to_string(r.problems.size()) + " problem" +
                                        (r.problems.size() == 1 ? "" : "s") + ", checked as " + as);
  return r;
}

namespace {

RomSetResult check_rom_set(const std::filesystem::path &path, const GameDesc *want, const RomProgress &progress,
                           std::vector<FileFact> &facts) {
  RomSetResult result;
  // A set that cannot be read is said of the game it was given for (else the default one).
  result.game = want ? want : &default_game();
  std::string shown = path_to_utf8(path.filename().empty() ? path : path.filename());
  std::error_code ec;
  std::unique_ptr<Source> source;
  const bool folder = std::filesystem::is_directory(path, ec);
  if (folder) {
    source = std::make_unique<FolderSource>(path);
  } else if (std::filesystem::is_regular_file(path, ec)) {
    auto zip = std::make_unique<ZipSource>();
    if (!zip->open(path)) {
      result.problems.push_back({shown, RomProblem::Kind::kNotZip});
      return result;
    }
    source = std::move(zip);
  } else {
    result.problems.push_back({shown, RomProblem::Kind::kNotFound});
    return result;
  }

  // A set passed around wrapped: a zip (or a folder) that holds none of a set's files itself but one zip, at any
  // depth, is read as that zip. It is unpacked into memory, never beside the player's file. Several are not guessed
  // between.
  if (!holds_set_file(source->entries())) {
    std::vector<Entry> zips;
    if (folder)
      zips = folder_zips(path);
    else
      for (const Entry &e : source->entries())
        if (is_zip_name(e.shown)) zips.push_back(e);
    if (zips.size() > 1) {
      RomProblem p{shown, RomProblem::Kind::kSeveralZips};
      p.size = zips.size();
      p.folder = folder;
      // Named, the first few of them (a folder of downloads, or MAME's roms folder, can hold many): first the zip
      // named for the game it was given for, then any named for a game's MAME set, then the rest by name.
      auto rank = [&](const Entry &e) {
        if (want && e.base == std::string(want->mame_set) + ".zip") return 0;
        for (const GameDesc &g : games())
          if (e.base == std::string(g.mame_set) + ".zip") return 1;
        return 2;
      };
      std::sort(zips.begin(), zips.end(), [&](const Entry &a, const Entry &b) {
        const int ra = rank(a), rb = rank(b);
        return ra != rb ? ra < rb : a.shown < b.shown;
      });
      for (size_t i = 0; i < zips.size() && i < 4; ++i) p.detail += (i ? ", " : "") + zip_shown(zips[i].shown);
      if (zips.size() > 4) p.detail += ", ...";
      result.problems.push_back(p);
      return result;
    }
    if (zips.size() == 1) {
      const Entry &z = zips[0];
      result.inner = zip_shown(z.shown);
      auto inner = std::make_unique<ZipSource>();
      bool opened = false;
      if (folder) {
        opened = inner->open(z.file);
      } else {
        std::vector<uint8_t> blob;
        RomProblem why;
        try {
          opened = source->read(z, blob, why) && inner->open(std::move(blob));
        } catch (const std::bad_alloc &) {
          opened = false;  // too large to hold
        }
      }
      if (!opened) {
        RomProblem p{shown, RomProblem::Kind::kInnerUnreadable};
        p.other = result.inner;
        result.problems.push_back(p);
        result.inner.clear();  // nothing was read from it: the problem names it
        return result;
      }
      source = std::move(inner);
      shown = z.base;
    }
  }

  // Which game: the best fit; on a tie, the one listed first (the playable game).
  result.game = &default_game();
  int best = 0;
  for (const GameDesc &g : games()) {
    const int s = score(g, source->entries());
    if (s > best) {
      best = s;
      result.game = &g;
    }
  }
  if (want && result.game != want) {
    // Offered for another game: said of the set as a whole when its files are the other game's, then checked as the
    // game it was offered for, so each of that game's files says what is wrong with it.
    if (best > score(*want, source->entries())) {
      RomProblem p{shown, RomProblem::Kind::kSetOfOtherGame};
      p.game_en = game_en(*result.game);
      p.game_ja = game_ja(*result.game);
      p.other = want->id;
      result.problems.push_back(p);
    }
    result.game = want;
  }
  const GameDesc &game = *result.game;
  if (!game.playable) {
    RomProblem p{shown, RomProblem::Kind::kLaterGame};
    p.game_en = game.title_en;
    p.game_ja = game.title_ja;
    p.other = game.mame_set;
    result.problems.push_back(p);
    return result;
  }
  const std::vector<Known> others = others_of(game);
  auto other_game = [&](uint32_t crc) -> const Known * {
    for (const Known &k : others)
      if (k.crc == crc) return &k;
    return nullptr;
  };

  RomMarks marks{};
  auto tell = [&](int reading) {
    if (!progress) return;
    for (int i = 0; i < reading; ++i) marks[static_cast<size_t>(i)] = rom_marks(game, result.problems)[static_cast<size_t>(i)];
    if (reading < 4) marks[static_cast<size_t>(reading)] = RomMark::kReading;
    progress(game, marks, result.inner);
  };
  for (int i = 0; i < 4; ++i) {
    tell(i);
    const RomFileSpec &spec = game.files[i];
    const Entry *pick = nullptr;
    for (const Entry &e : source->entries()) {
      if (e.base != spec.name) continue;
      // A merged set can hold another game's file of the same name: take the one that matches, if any.
      if (!pick || (e.size == spec.size && e.crc == spec.crc)) pick = &e;
    }
    RomProblem p{spec.name};
    FileFact fact;
    fact.name = spec.name;
    fact.want_size = spec.size;
    fact.want_crc = spec.crc;
    if (pick) {
      fact.found = true;
      fact.size = pick->size;
      fact.crc = pick->crc;
    }
    // Said in English, as the log is written; after the last problem was added, or "good".
    struct Said {
      std::vector<FileFact> &facts;
      FileFact &fact;
      const std::vector<RomProblem> &problems;
      size_t before;
      ~Said() {
        const RomProblem *p = problems.size() > before ? &problems.back() : nullptr;
        // The sums are on the line already: a wrong one is said in a few words.
        fact.result = !p                                    ? "good"
                      : p->kind == RomProblem::Kind::kBadCrc ? "the CRC-32 does not match: damaged, or another version"
                                                             : describe_with(*p, tr_en, p->game_en);
        facts.push_back(fact);
      }
    } said{facts, fact, result.problems, result.problems.size()};
    if (!pick) {
      // Another game's file in the same slot (its name ends the same way, as ibarablk_u4 does ibara_u4) says which
      // set this is.
      p.kind = RomProblem::Kind::kMissing;
      const std::string own = spec.name;
      const size_t us = own.rfind('_');
      const std::string slot = "_" + (us == std::string::npos ? own : own.substr(us + 1));
      for (const Entry &e : source->entries())
        for (const Known &k : others) {
          if (e.base == k.name && k.name != own && k.name.size() > slot.size() &&
              k.name.compare(k.name.size() - slot.size(), slot.size(), slot) == 0) {
            p.kind = RomProblem::Kind::kMissingOther;
            p.other = k.name;
            p.game_en = k.en;
            p.game_ja = k.ja;
          }
        }
      result.problems.push_back(p);
      continue;
    }
    if (pick->size != spec.size) {
      p.kind = RomProblem::Kind::kWrongSize;
      p.size = pick->size;
      p.expected = spec.size;
      result.problems.push_back(p);
      continue;
    }
    auto crc_problem = [&](uint32_t crc) {
      if (const Known *k = other_game(crc)) {
        p.kind = RomProblem::Kind::kOtherGame;
        p.game_en = k->en;
        p.game_ja = k->ja;
      } else {
        p.kind = RomProblem::Kind::kBadCrc;
        p.size = crc;
        p.expected = spec.crc;
      }
      p.other = game.mame_set;
      result.problems.push_back(p);
    };
    if (pick->crc && *pick->crc != spec.crc) {
      crc_problem(*pick->crc);
      continue;
    }
    std::vector<uint8_t> data;
    if (!source->read(*pick, data, p)) {
      result.problems.push_back(p);
      continue;
    }
    const uint32_t crc = ibara::crc32(0, data.data(), data.size());
    fact.crc = crc;
    if (crc != spec.crc) {
      crc_problem(crc);
      continue;
    }
    result.files.data[i] = std::move(data);
  }
  tell(4);
  if (!result.problems.empty()) result.files = RomFiles{};
  return result;
}

// The problem in words from the language `t` gives (the one in use, or English for the log); `game` is the other
// game's name in that language.
std::string describe_with(const RomProblem &p, const char *(*t)(S), const std::string &game) {
  using K = RomProblem::Kind;
  switch (p.kind) {
    case K::kNotFound: return t(S::kRomNotFound);
    case K::kNotZip: return t(S::kRomNotZip);
    case K::kMissing: return t(S::kRomMissing);
    case K::kMissingOther: return format(t(S::kRomMissingOther), {p.other, game});
    case K::kWrongSize: return format(t(S::kRomWrongSize), {grouped(p.size), grouped(p.expected)});
    case K::kOtherGame: return format(t(S::kRomOtherGame), {game, p.other});
    case K::kBadCrc: return format(t(S::kRomBadCrc), {hex8(p.size), hex8(p.expected)});
    case K::kZipDamaged: return t(S::kRomZipDamaged);
    case K::kUnpackFailed: return format(t(S::kRomUnpackFailed), {p.detail});
    case K::kOpenFailed: return t(S::kRomOpenFailed);
    case K::kReadFailed: return t(S::kRomReadFailed);
    case K::kLaterGame: return format(t(S::kRomLaterGame), {game, p.other});
    case K::kSetOfOtherGame: {
      const GameDesc *wanted = game_by_id(p.other);
      const std::string name = !wanted ? p.other : t == tr && japanese() ? wanted->title_ja : wanted->title_en;
      return format(t(S::kRomSetOtherGame), {game, name});
    }
    case K::kSeveralZips:
      return format(t(p.folder ? S::kRomSeveralZipsFolder : S::kRomSeveralZips), {std::to_string(p.size), p.detail});
    case K::kInnerUnreadable: return format(t(S::kRomInnerUnreadable), {p.other});
  }
  return {};
}

// The set itself could not be read, or is not one this release plays: nothing is known of its files.
bool set_unread(const RomProblem &p) {
  using K = RomProblem::Kind;
  return p.kind == K::kNotFound || p.kind == K::kNotZip || p.kind == K::kLaterGame || p.kind == K::kSeveralZips ||
         p.kind == K::kInnerUnreadable;
}

}  // namespace

RomMarks rom_marks(const GameDesc &game, const std::vector<RomProblem> &problems) {
  RomMarks out;
  out.fill(std::any_of(problems.begin(), problems.end(), set_unread) ? RomMark::kUnread : RomMark::kOk);
  for (const RomProblem &p : problems)
    for (size_t i = 0; i < out.size(); ++i)
      if (p.file == game.files[i].name && p.kind != RomProblem::Kind::kSetOfOtherGame && !set_unread(p))
        out[i] = p.kind == RomProblem::Kind::kMissing || p.kind == RomProblem::Kind::kMissingOther ? RomMark::kMissing
                                                                                                    : RomMark::kBad;
  return out;
}

std::string check_note(const RomProblem &p) {
  using K = RomProblem::Kind;
  const std::string game = japanese() ? p.game_ja : p.game_en;
  // The game alone, where its file's name or the check's own table gives its MAME set.
  const std::string title = game.substr(0, std::min(game.find(" (MAME "), game.find("（MAME ")));
  switch (p.kind) {
    case K::kMissing: return {};
    case K::kNotFound: return tr(S::kCheckNotFound);
    case K::kNotZip: return tr(S::kCheckNotZip);
    case K::kMissingOther: return format(tr(S::kCheckMissingOther), {p.other, title});
    case K::kWrongSize: return format(tr(S::kCheckWrongSize), {grouped(p.size)});
    case K::kOtherGame: return format(tr(S::kCheckOtherGame), {game});
    case K::kBadCrc: return format(tr(S::kCheckBadCrc), {hex8(p.size)});
    case K::kZipDamaged: return tr(S::kCheckZipDamaged);
    case K::kUnpackFailed: return format(tr(S::kCheckUnpackFailed), {p.detail});
    case K::kOpenFailed: return tr(S::kCheckOpenFailed);
    case K::kReadFailed: return tr(S::kCheckReadFailed);
    case K::kLaterGame: return format(tr(S::kCheckLaterGame), {game});
    case K::kSetOfOtherGame: return format(tr(S::kCheckSetOtherGame), {title});
    case K::kSeveralZips: return format(tr(S::kCheckSeveralZips), {std::to_string(p.size), p.detail});
    case K::kInnerUnreadable: return format(tr(S::kCheckInnerUnreadable), {p.other});
  }
  return {};
}

const RomProblem *other_game_problem(const std::vector<RomProblem> &problems) {
  for (const RomProblem &p : problems)
    if (p.kind == RomProblem::Kind::kSetOfOtherGame) return &p;
  return nullptr;
}

std::string describe_other_game(const RomProblem &p) {
  const GameDesc *wanted = game_by_id(p.other);
  if (!wanted) return describe(p);
  return format(tr(S::kGdSetOtherGame),
                {japanese() ? p.game_ja : p.game_en, japanese() ? wanted->title_ja : wanted->title_en, wanted->mame_set});
}

std::string describe(const RomProblem &p) { return describe_with(p, tr, japanese() ? p.game_ja : p.game_en); }

std::string describe(const std::vector<RomProblem> &problems) {
  std::string out;
  for (const RomProblem &p : problems) out += "  " + p.file + ": " + describe_with(p, tr_en, p.game_en) + "\n";
  return out;
}

}  // namespace rg
