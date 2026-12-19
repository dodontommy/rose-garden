#include "romset.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <optional>

#include "crc32.h"
#include "miniz.h"
#include "roms.h"
#include "utf8.h"

namespace rg {

const char *const kRomNames[4] = {"ibara_u4", "u2", "u23", "u24"};

namespace {

struct Spec {
  const char *name;
  size_t size;
  uint32_t crc;
};

// MAME 0.289, src/mame/cave/cv1k.cpp, ROM_START( ibara ).
constexpr Spec kSpecs[4] = {
    {"ibara_u4", ibara::Roms::kProgramSize, 0xd5fb6657},
    {"u2", ibara::Roms::kNandSize, 0x55840976},
    {"u23", ibara::Roms::kSoundHalf, 0xee5e585d},
    {"u24", ibara::Roms::kSoundHalf, 0xf0aa3cb6},
};

// Files of the other sets on the same board that share names or slots with ibara's (cv1k.cpp, ROM_START( ibarao ),
// ( ibarablk ) and ( ibarablka )), so a wrong set can be named.
struct Other {
  const char *name;
  uint32_t crc;
  const char *game;
};
constexpr Other kOthers[] = {
    {"ibarao_u4", 0x8e6c155d, "the older Ibara revision (MAME ibarao)"},
    {"ibarablk_u4", 0xee1f1f77, "Ibara Kuro Black Label (MAME ibarablk)"},
    {"ibarablk_u2", 0x5e46be44, "Ibara Kuro Black Label (MAME ibarablk)"},
    {"u23", 0xa436bb22, "Ibara Kuro Black Label (MAME ibarablk)"},
    {"u24", 0xd11ab6b6, "Ibara Kuro Black Label (MAME ibarablk)"},
    {"ibarablka_u4", 0xa9d43839, "Ibara Kuro Black Label (MAME ibarablka)"},
    {"ibarablka_u2", 0x33400d96, "Ibara Kuro Black Label (MAME ibarablka)"},
};

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string base_name(const std::string &stored) {
  const size_t slash = stored.find_last_of("/\\");
  return lower(slash == std::string::npos ? stored : stored.substr(slash + 1));
}

std::string grouped(uint64_t n) {
  std::string digits = std::to_string(n), out;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i != 0 && (digits.size() - i) % 3 == 0) out += ',';
    out += digits[i];
  }
  return out;
}

std::string hex8(uint32_t v) {
  char b[9];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}

const char *other_game_by_crc(uint32_t crc) {
  for (const Other &o : kOthers)
    if (o.crc == crc) return o.game;
  return nullptr;
}

// One file the set holds.
struct Entry {
  std::string base;            // file name without folders, lower case
  std::string shown;           // as stored, for messages
  uint64_t size = 0;
  std::optional<uint32_t> crc;  // known without reading it (a zip's directory)
  unsigned zip_index = 0;
  std::filesystem::path file;  // a folder's file
};

// The set's files, read from a zip or a folder.
class Source {
 public:
  virtual ~Source() = default;
  virtual const std::vector<Entry> &entries() const = 0;
  // Reads the file. Returns an error text, or an empty string with `out` filled.
  virtual std::string read(const Entry &e, std::vector<uint8_t> &out) = 0;
};

class ZipSource final : public Source {
 public:
  ~ZipSource() override {
    if (open_) mz_zip_reader_end(&zip_);
  }
  // Returns an error text, or an empty string.
  std::string open(const std::filesystem::path &path) {
    mz_zip_zero_struct(&zip_);
    if (!mz_zip_reader_init_file(&zip_, path_to_utf8(path).c_str(), 0))
      return "cannot be opened as a zip file";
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
    return {};
  }
  const std::vector<Entry> &entries() const override { return entries_; }
  std::string read(const Entry &e, std::vector<uint8_t> &out) override {
    out.assign(static_cast<size_t>(e.size), 0);
    // miniz inflates the file and checks it against the CRC-32 the zip stores.
    if (!mz_zip_reader_extract_to_mem(&zip_, e.zip_index, out.data(), out.size(), 0)) {
      const mz_zip_error err = mz_zip_get_last_error(&zip_);
      out.clear();
      if (err == MZ_ZIP_CRC_CHECK_FAILED || err == MZ_ZIP_DECOMPRESSION_FAILED)
        return "is damaged inside the zip (it does not unpack to the CRC-32 the zip gives)";
      return std::string("could not be unpacked (") + mz_zip_get_error_string(err) + ")";
    }
    return {};
  }

 private:
  mz_zip_archive zip_;
  bool open_ = false;
  std::vector<Entry> entries_;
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
  std::string read(const Entry &e, std::vector<uint8_t> &out) override {
    std::FILE *f = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&f, e.file.c_str(), L"rb") != 0) f = nullptr;
#else
    f = std::fopen(e.file.c_str(), "rb");
#endif
    if (!f) return "could not be opened";
    out.assign(static_cast<size_t>(e.size), 0);
    const size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    if (got != out.size()) {
      out.clear();
      return "could not be read";
    }
    return {};
  }

 private:
  std::vector<Entry> entries_;
};

}  // namespace

RomSetResult read_rom_set(const std::filesystem::path &path) {
  RomSetResult result;
  const std::string shown = path_to_utf8(path.filename().empty() ? path : path.filename());
  std::error_code ec;
  std::unique_ptr<Source> source;
  if (std::filesystem::is_directory(path, ec)) {
    source = std::make_unique<FolderSource>(path);
  } else if (std::filesystem::is_regular_file(path, ec)) {
    auto zip = std::make_unique<ZipSource>();
    if (std::string e = zip->open(path); !e.empty()) {
      result.problems.push_back({shown, e});
      return result;
    }
    source = std::move(zip);
  } else {
    result.problems.push_back({shown, "was not found"});
    return result;
  }

  for (int i = 0; i < 4; ++i) {
    const Spec &spec = kSpecs[i];
    const Entry *pick = nullptr;
    for (const Entry &e : source->entries()) {
      if (e.base != spec.name) continue;
      // A merged set can hold another game's file of the same name: take the one that matches, if any.
      if (!pick || (e.size == spec.size && e.crc == spec.crc)) pick = &e;
    }
    if (!pick) {
      // Another game's file in the same slot (its name ends the same way, as ibarablk_u4 does ibara_u4) says
      // which set this is.
      std::string what = "is missing";
      const std::string slot = std::string("_") + (i == 0 ? "u4" : spec.name);
      for (const Entry &e : source->entries())
        for (const Other &o : kOthers) {
          const std::string other = o.name;
          if (e.base == other && other != spec.name && other.size() > slot.size() &&
              other.compare(other.size() - slot.size(), slot.size(), slot) == 0)
            what = "is missing; the set holds " + other + ", from " + o.game;
        }
      result.problems.push_back({spec.name, what});
      continue;
    }
    if (pick->size != spec.size) {
      result.problems.push_back(
          {spec.name, "is " + grouped(pick->size) + " bytes; it should be " + grouped(spec.size)});
      continue;
    }
    if (pick->crc && *pick->crc != spec.crc) {
      const char *game = other_game_by_crc(*pick->crc);
      result.problems.push_back(
          {spec.name, game ? std::string("is from ") + game + ", not from ibara"
                           : "is damaged or from another version: CRC-32 " + hex8(*pick->crc) + ", expected " +
                                 hex8(spec.crc)});
      continue;
    }
    std::vector<uint8_t> data;
    if (std::string e = source->read(*pick, data); !e.empty()) {
      result.problems.push_back({spec.name, e});
      continue;
    }
    const uint32_t crc = ibara::crc32(0, data.data(), data.size());
    if (crc != spec.crc) {
      const char *game = other_game_by_crc(crc);
      result.problems.push_back(
          {spec.name, game ? std::string("is from ") + game + ", not from ibara"
                           : "is damaged or from another version: CRC-32 " + hex8(crc) + ", expected " +
                                 hex8(spec.crc)});
      continue;
    }
    result.files.data[i] = std::move(data);
  }
  if (!result.problems.empty()) result.files = RomFiles{};
  return result;
}

std::string describe(const std::vector<RomProblem> &problems) {
  std::string out;
  for (const RomProblem &p : problems) out += "  " + p.file + ": " + p.what + "\n";
  return out;
}

}  // namespace rg
