#include "release_check.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>

#include "app.h"
#include "miniz.h"
#include "replay.h"
#include "settings.h"
#include "update.h"
#include "utf8.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#else
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char **environ;
#endif

namespace rg {
namespace {

std::string lower(std::string s) {
  for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool read_file(const std::filesystem::path &p, std::vector<uint8_t> &out) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return !in.bad();
}

#ifdef _WIN32
std::wstring wide(const std::string &s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

// One argument as the C runtime reads it back from a command line.
std::wstring quoted(const std::wstring &a) {
  if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
  std::wstring out = L"\"";
  for (size_t i = 0;; ++i) {
    size_t slashes = 0;
    while (i < a.size() && a[i] == L'\\') {
      ++i;
      ++slashes;
    }
    if (i == a.size()) {
      out.append(slashes * 2, L'\\');
      break;
    }
    if (a[i] == L'"') {
      out.append(slashes * 2 + 1, L'\\');
    } else {
      out.append(slashes, L'\\');
    }
    out += a[i];
  }
  return out + L"\"";
}

std::string last_error() {
  const DWORD e = GetLastError();
  char *msg = nullptr;
  FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                 e, 0, reinterpret_cast<char *>(&msg), 0, nullptr);
  std::string s = msg ? msg : "error " + std::to_string(e);
  if (msg) LocalFree(msg);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == '.')) s.pop_back();
  return s;
}
#endif

}  // namespace

std::filesystem::path release_zip(const std::filesystem::path &exe_dir) {
  return exe_dir / "package" / ("RoseGarden-" + std::string(program_version()) + "-windows-x64.zip");
}

std::filesystem::path release_tarball(const std::filesystem::path &exe_dir) {
  return exe_dir / "package" / ("RoseGarden-" + std::string(program_version()) + "-linux-x86_64.tar.gz");
}

std::filesystem::path release_appimage(const std::filesystem::path &exe_dir) {
  return exe_dir / "package" / ("RoseGarden-" + std::string(program_version()) + "-linux-x86_64.AppImage");
}

std::filesystem::path package_dir() {
  std::filesystem::path own = program_dir().lexically_normal();
  if (!own.empty() && own.filename().empty()) own = own.parent_path();  // SDL's answer ends with a separator
#ifdef __APPLE__
  const std::filesystem::path contents = own.parent_path(), app = contents.parent_path();
  if (own.filename() == "Resources" && contents.filename() == "Contents" && app.extension() == ".app")
    return app.parent_path() / "package";
#endif
  return own / "package";
}

std::filesystem::path release_mac_zip(const std::string &word) {
  return package_dir() / ("RoseGarden-" + std::string(program_version()) + "-macos-" + word + ".zip");
}

std::string zip_names(const std::filesystem::path &zip, std::vector<std::string> &files,
                      std::vector<std::string> &links) {
  files.clear();
  links.clear();
  mz_zip_archive z{};
  if (!mz_zip_reader_init_file(&z, path_to_utf8(zip).c_str(), 0))
    return path_to_utf8(zip) + " cannot be read as a zip: " + mz_zip_get_error_string(mz_zip_get_last_error(&z));
  std::string error;
  const mz_uint n = mz_zip_reader_get_num_files(&z);
  for (mz_uint i = 0; i < n; ++i) {
    mz_zip_archive_file_stat st{};
    if (!mz_zip_reader_file_stat(&z, i, &st)) {
      error = "entry " + std::to_string(i) + " of the zip cannot be read";
      break;
    }
    if (st.m_is_directory) continue;
    files.push_back(st.m_filename);
    // A Unix mode, where the zip was made on a Unix (the high half of the external attributes): S_IFLNK is a link.
    const unsigned mode = static_cast<unsigned>(st.m_external_attr >> 16);
    if ((st.m_version_made_by >> 8) == 3 && (mode & 0170000) == 0120000) links.push_back(st.m_filename);
  }
  mz_zip_reader_end(&z);
  std::sort(files.begin(), files.end());
  return error;
}

#ifndef _WIN32
namespace {

// SHA-256 as FIPS 180-4 gives it.
void sha256(const std::vector<uint8_t> &data, uint8_t out[32]) {
  static const uint32_t k[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
      0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
      0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
      0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
      0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
      0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
      0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
      0xc67178f2};
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  const auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
  // The message, a 1 bit, zeros to 56 bytes past a multiple of 64, and its length in bits (big-endian).
  std::vector<uint8_t> m = data;
  const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
  m.push_back(0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  for (int i = 7; i >= 0; --i) m.push_back(static_cast<uint8_t>(bits >> (8 * i)));
  for (size_t at = 0; at < m.size(); at += 64) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = static_cast<uint32_t>(m[at + 4 * i]) << 24 | static_cast<uint32_t>(m[at + 4 * i + 1]) << 16 |
             static_cast<uint32_t>(m[at + 4 * i + 2]) << 8 | m[at + 4 * i + 3];
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
      const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
  }
  for (int i = 0; i < 8; ++i)
    for (int j = 0; j < 4; ++j) out[4 * i + j] = static_cast<uint8_t>(h[i] >> (24 - 8 * j));
}

}  // namespace
#endif

std::string file_sha256(const std::filesystem::path &p, std::string &hex) {
  hex.clear();
  std::vector<uint8_t> d;
  if (!read_file(p, d)) return "cannot read " + path_to_utf8(p);
  uint8_t sum[32] = {};
#ifdef _WIN32
  const NTSTATUS st = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, d.data(), static_cast<ULONG>(d.size()), sum,
                                 sizeof sum);
  if (st < 0) return "Windows could not hash " + path_to_utf8(p) + " (status " + std::to_string(st) + ")";
#else
  sha256(d, sum);
#endif
  static const char *digits = "0123456789abcdef";
  for (const uint8_t b : sum) {
    hex += digits[b >> 4];
    hex += digits[b & 15];
  }
  return {};
}

std::string unpack_tar_gz(const std::filesystem::path &tgz, const std::filesystem::path &to,
                          std::vector<TarEntry> &entries) {
  entries.clear();
  std::vector<uint8_t> z;
  if (!read_file(tgz, z)) return "cannot read " + path_to_utf8(tgz);
  // The gzip wrapper (RFC 1952): its header, the deflate stream, the CRC-32 and size of what it holds.
  if (z.size() < 18 || z[0] != 0x1f || z[1] != 0x8b || z[2] != 8) return path_to_utf8(tgz) + " is not gzip";
  const uint8_t flags = z[3];
  size_t at = 10;
  if (flags & 4) at += 2 + (z[at] | (z[at + 1] << 8));  // FEXTRA
  for (const uint8_t f : {uint8_t{8}, uint8_t{16}})      // FNAME, FCOMMENT: zero-ended
    if (flags & f) {
      while (at < z.size() && z[at]) ++at;
      ++at;
    }
  if (flags & 2) at += 2;  // FHCRC
  if (at + 8 > z.size()) return path_to_utf8(tgz) + ": its gzip header runs past its end";
  size_t size = 0;
  void *raw = tinfl_decompress_mem_to_heap(z.data() + at, z.size() - at - 8, &size, 0);
  if (!raw) return path_to_utf8(tgz) + ": its deflate stream cannot be read";
  std::vector<uint8_t> tar(static_cast<uint8_t *>(raw), static_cast<uint8_t *>(raw) + size);
  mz_free(raw);
  const size_t tail = z.size() - 8;
  const uint32_t crc = z[tail] | z[tail + 1] << 8 | z[tail + 2] << 16 | static_cast<uint32_t>(z[tail + 3]) << 24;
  const uint32_t isize = z[tail + 4] | z[tail + 5] << 8 | z[tail + 6] << 16 | static_cast<uint32_t>(z[tail + 7]) << 24;
  if (static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, tar.data(), tar.size())) != crc ||
      static_cast<uint32_t>(tar.size()) != isize)
    return path_to_utf8(tgz) + ": what it holds does not match its CRC-32 and size";

  std::error_code ec;
  std::filesystem::remove_all(to, ec);
  std::filesystem::create_directories(to, ec);
  if (ec) return "cannot make " + path_to_utf8(to) + ": " + ec.message();
  const auto field = [&](size_t h, size_t off, size_t len) {
    std::string s(reinterpret_cast<const char *>(tar.data() + h + off), len);
    return s.substr(0, s.find('\0'));
  };
  const auto octal = [&](size_t h, size_t off, size_t len) {
    uint64_t v = 0;
    for (const char c : field(h, off, len))
      if (c >= '0' && c <= '7') v = v * 8 + static_cast<uint64_t>(c - '0');
    return v;
  };
  for (size_t h = 0; h + 512 <= tar.size();) {
    if (std::all_of(tar.begin() + static_cast<std::ptrdiff_t>(h), tar.begin() + static_cast<std::ptrdiff_t>(h + 512),
                    [](uint8_t b) { return b == 0; }))
      break;  // the end: two blocks of zeros
    // Its header's checksum: the sum of its bytes with the checksum's own eight as spaces.
    uint64_t sum = 0;
    for (size_t i = 0; i < 512; ++i) sum += (i >= 148 && i < 156) ? ' ' : tar[h + i];
    if (sum != octal(h, 148, 8)) return "the entry at byte " + std::to_string(h) + " has a damaged header";
    if (field(h, 257, 5) != "ustar") return "the entry at byte " + std::to_string(h) + " is not ustar";
    TarEntry e;
    const std::string prefix = field(h, 345, 155);
    e.name = (prefix.empty() ? "" : prefix + "/") + field(h, 0, 100);
    e.type = tar[h + 156] ? static_cast<char>(tar[h + 156]) : '0';
    e.mode = static_cast<unsigned>(octal(h, 100, 8));
    e.link = field(h, 157, 100);
    const uint64_t length = octal(h, 124, 12);
    const size_t data = h + 512;
    if (data + length > tar.size()) return e.name + " runs past the end of the tar file";
    h = data + static_cast<size_t>((length + 511) / 512 * 512);
    while (!e.name.empty() && e.name.back() == '/') e.name.pop_back();
    const bool unsafe = e.name.empty() || e.name[0] == '/' || e.name.find('\\') != std::string::npos ||
                        ("/" + e.name + "/").find("/../") != std::string::npos ||
                        ("/" + e.name + "/").find("/./") != std::string::npos;
    if (unsafe) return "the tar file holds an entry named \"" + e.name + "\", which would land outside its folder";
    const std::filesystem::path out = to / path_from_utf8(e.name);
    if (e.type == '5') {
      std::filesystem::create_directories(out, ec);
    } else if (e.type == '0') {
      std::filesystem::create_directories(out.parent_path(), ec);
      std::ofstream f(out, std::ios::binary | std::ios::trunc);
      f.write(reinterpret_cast<const char *>(tar.data() + data), static_cast<std::streamsize>(length));
      f.close();
      if (!f) return "cannot write " + path_to_utf8(out);
    } else if (e.type == '2') {
      // A link stays a link, and only to a place inside the folder.
      if (e.link.empty() || e.link[0] == '/' || ("/" + e.link + "/").find("/../") != std::string::npos)
        return e.name + " is a link out of its folder (" + e.link + ")";
      std::filesystem::create_directories(out.parent_path(), ec);
      std::filesystem::create_symlink(path_from_utf8(e.link), out, ec);
      if (ec) return "cannot make the link " + path_to_utf8(out) + ": " + ec.message();
    } else {
      return e.name + " is a tar entry of type '" + std::string(1, e.type) + "', which a plain folder does not hold";
    }
    if (e.type != '2')
      std::filesystem::permissions(out, static_cast<std::filesystem::perms>(e.mode & 07777),
                                   std::filesystem::perm_options::replace, ec);
    entries.push_back(e);
  }
  std::sort(entries.begin(), entries.end(), [](const TarEntry &a, const TarEntry &b) { return a.name < b.name; });
  return {};
}

std::string elf_needs(const std::filesystem::path &exe, ElfNeeds &out) {
  out = ElfNeeds{};
  std::vector<uint8_t> d;
  if (!read_file(exe, d)) return "cannot read " + path_to_utf8(exe);
  const auto u16 = [&](size_t at) -> uint64_t { return at + 2 <= d.size() ? d[at] | (d[at + 1] << 8) : 0; };
  const auto u32 = [&](size_t at) -> uint64_t { return at + 4 <= d.size() ? u16(at) | (u16(at + 2) << 16) : 0; };
  const auto u64 = [&](size_t at) -> uint64_t { return at + 8 <= d.size() ? u32(at) | (u32(at + 4) << 32) : 0; };
  if (d.size() < 64 || d[0] != 0x7f || d[1] != 'E' || d[2] != 'L' || d[3] != 'F')
    return path_to_utf8(exe) + " is not a Linux program (no ELF header)";
  if (d[4] != 2 || d[5] != 1) return path_to_utf8(exe) + " is not a 64-bit little-endian ELF";
  if (u16(18) != 62) return path_to_utf8(exe) + " is not an x86-64 program";
  const size_t phoff = static_cast<size_t>(u64(32)), phentsize = static_cast<size_t>(u16(54));
  const size_t phnum = static_cast<size_t>(u16(56));
  struct Load {
    uint64_t vaddr, offset, size;
  };
  std::vector<Load> loads;
  uint64_t dyn_off = 0, dyn_size = 0;
  for (size_t i = 0; i < phnum; ++i) {
    const size_t p = phoff + i * phentsize;
    const uint64_t type = u32(p), offset = u64(p + 8), vaddr = u64(p + 16), filesz = u64(p + 32);
    if (type == 1) loads.push_back({vaddr, offset, filesz});  // PT_LOAD
    if (type == 2) {                                          // PT_DYNAMIC
      dyn_off = offset;
      dyn_size = filesz;
    }
    if (type == 3 && offset < d.size()) {  // PT_INTERP
      const auto b = d.begin() + static_cast<std::ptrdiff_t>(offset);
      out.interpreter.assign(b, std::find(b, d.end(), 0));
    }
  }
  if (!dyn_size) return path_to_utf8(exe) + " has no dynamic section (linked statically?)";
  const auto file_offset = [&](uint64_t vaddr) -> uint64_t {
    for (const Load &l : loads)
      if (vaddr >= l.vaddr && vaddr < l.vaddr + l.size) return l.offset + (vaddr - l.vaddr);
    return 0;
  };
  uint64_t strtab = 0, strsz = 0;
  std::vector<uint64_t> needed;
  for (uint64_t at = dyn_off; at + 16 <= dyn_off + dyn_size && at + 16 <= d.size(); at += 16) {
    const uint64_t tag = u64(static_cast<size_t>(at)), val = u64(static_cast<size_t>(at + 8));
    if (tag == 0) break;
    if (tag == 1) needed.push_back(val);  // DT_NEEDED
    if (tag == 5) strtab = val;           // DT_STRTAB
    if (tag == 10) strsz = val;           // DT_STRSZ
  }
  const uint64_t str = file_offset(strtab);
  if (!str || str + strsz > d.size()) return path_to_utf8(exe) + ": its dynamic string table is not in the file";
  for (const uint64_t n : needed) {
    if (n >= strsz) return path_to_utf8(exe) + " names a library outside its string table";
    const auto b = d.begin() + static_cast<std::ptrdiff_t>(str + n);
    out.libraries.emplace_back(b, std::find(b, d.begin() + static_cast<std::ptrdiff_t>(str + strsz), 0));
  }
  // The version names it asks for are strings of the same table ("GLIBC_2.34"); the newest of glibc's is its need.
  const std::string table(reinterpret_cast<const char *>(d.data() + str), static_cast<size_t>(strsz));
  for (size_t at = 0; at < table.size(); at += std::strlen(table.c_str() + at) + 1) {
    const std::string s = table.c_str() + at;
    if (s.rfind("GLIBC_2.", 0) == 0 && (out.newest_glibc.empty() || compare_glibc(s, out.newest_glibc) > 0))
      out.newest_glibc = s;
  }
  return {};
}

int compare_glibc(const std::string &a, const std::string &b) {
  const auto strip = [](const std::string &s) { return s.rfind("GLIBC_", 0) == 0 ? s.substr(6) : s; };
  return compare_versions(strip(a), strip(b));
}

bool stock_library(const std::string &soname) {
  // glibc's own libraries (every glibc system has them, and the program needs nothing newer than glibc 2.35:
  // packaging/linux/build.py builds against Ubuntu 22.04's) and the x86-64 loader.
  static const char *const glibc[] = {"libc.so.6",      "libm.so.6",       "libdl.so.2",       "libpthread.so.0",
                                      "librt.so.1",     "libresolv.so.2",  "libutil.so.1",     "ld-linux-x86-64.so.2",
                                      "libanl.so.1",    "libmvec.so.1"};
  for (const char *g : glibc)
    if (soname == g) return true;
  return false;
}

std::string launcher_program(const json::Value &manifest, const std::vector<std::string> &files, bool windows,
                             bool appimage) {
  std::vector<std::string> there;
  if (const json::Value *start = manifest.get("start"))
    if (const json::Value *p = start->get("program"); p && p->is(json::Value::Type::kArray))
      for (const json::Value &v : p->array) {
        const std::string l = lower(v.string);
        const bool is_appimage = l.size() > 9 && l.substr(l.size() - 9) == ".appimage";
        // A Mac app is a folder: it is there when something inside it is.
        const bool is_app = l.size() > 4 && l.substr(l.size() - 4) == ".app";
        const std::string inside = v.string + "/";
        const bool in_release =
            is_app ? std::any_of(files.begin(), files.end(), [&](const std::string &f) { return f.rfind(inside, 0) == 0; })
                   : std::find(files.begin(), files.end(), v.string) != files.end();
        if (appimage ? is_appimage : in_release) there.push_back(v.string);
      }
  for (const std::string &p : there) {
    const std::string l = lower(p);
    const std::string ext = l.size() > 4 ? l.substr(l.size() - 4) : "";
    const bool for_windows = ext == ".exe" || ext == ".cmd" || ext == ".bat";
    if (for_windows == windows) return p;
  }
  return there.empty() ? std::string() : there.front();
}

std::string unpack_zip(const std::filesystem::path &zip, const std::filesystem::path &to, std::vector<std::string> &names) {
  names.clear();
  std::error_code ec;
  std::filesystem::remove_all(to, ec);
  std::filesystem::create_directories(to, ec);
  if (ec) return "cannot make " + path_to_utf8(to) + ": " + ec.message();
  mz_zip_archive z{};
  if (!mz_zip_reader_init_file(&z, path_to_utf8(zip).c_str(), 0))
    return path_to_utf8(zip) + " cannot be read as a zip: " + mz_zip_get_error_string(mz_zip_get_last_error(&z));
  std::string error;
  const mz_uint n = mz_zip_reader_get_num_files(&z);
  for (mz_uint i = 0; i < n && error.empty(); ++i) {
    mz_zip_archive_file_stat st{};
    if (!mz_zip_reader_file_stat(&z, i, &st)) {
      error = "entry " + std::to_string(i) + " of the zip cannot be read";
      break;
    }
    std::string name = st.m_filename;
    if (st.m_is_directory) continue;
    // A name that would land outside the folder (or is not a plain relative path) is refused.
    const bool unsafe = name.empty() || name[0] == '/' || name.find('\\') != std::string::npos ||
                        name.find(':') != std::string::npos || ("/" + name + "/").find("/../") != std::string::npos;
    if (unsafe) {
      error = "the zip holds a file named \"" + name + "\", which would land outside its folder";
      break;
    }
    size_t size = 0;
    void *data = mz_zip_reader_extract_to_heap(&z, i, &size, 0);
    if (!data) {
      error = name + " cannot be unpacked: " + mz_zip_get_error_string(mz_zip_get_last_error(&z));
      break;
    }
    const std::filesystem::path out = to / path_from_utf8(name);
    std::filesystem::create_directories(out.parent_path(), ec);
    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
    f.close();
    mz_free(data);
    if (!f) error = "cannot write " + path_to_utf8(out);
    names.push_back(name);
  }
  mz_zip_reader_end(&z);
  std::sort(names.begin(), names.end());
  return error;
}

std::string pe_imports(const std::filesystem::path &exe, std::vector<std::string> &dlls) {
  dlls.clear();
  std::vector<uint8_t> d;
  if (!read_file(exe, d)) return "cannot read " + path_to_utf8(exe);
  auto u16 = [&](size_t at) -> uint32_t { return at + 2 <= d.size() ? d[at] | (d[at + 1] << 8) : 0; };
  auto u32 = [&](size_t at) -> uint32_t {
    return at + 4 <= d.size() ? d[at] | (d[at + 1] << 8) | (d[at + 2] << 16) | (static_cast<uint32_t>(d[at + 3]) << 24)
                              : 0;
  };
  if (d.size() < 0x40 || d[0] != 'M' || d[1] != 'Z') return "not a Windows program";
  const size_t pe = u32(0x3C);
  if (u32(pe) != 0x4550) return "not a Windows program (no PE header)";
  const size_t sections = u16(pe + 6), opt_size = u16(pe + 20), opt = pe + 24;
  const bool pe32plus = u16(opt) == 0x20B;
  const size_t dirs = opt + (pe32plus ? 112 : 96);
  const uint32_t import_rva = u32(dirs + 8);
  if (!import_rva) return {};
  auto offset = [&](uint32_t rva) -> size_t {
    for (size_t s = 0; s < sections; ++s) {
      const size_t h = opt + opt_size + 40 * s;
      const uint32_t va = u32(h + 12), vsize = std::max(u32(h + 8), u32(h + 16)), raw = u32(h + 20);
      if (rva >= va && rva < va + vsize) return raw + (rva - va);
    }
    return 0;
  };
  for (size_t at = offset(import_rva); at && at + 20 <= d.size(); at += 20) {
    const uint32_t name_rva = u32(at + 12);
    if (!name_rva) break;
    const size_t o = offset(name_rva);
    if (!o || o >= d.size()) return "the import table names a DLL outside the file";
    const auto end = std::find(d.begin() + static_cast<std::ptrdiff_t>(o), d.end(), 0);
    dlls.emplace_back(d.begin() + static_cast<std::ptrdiff_t>(o), end);
  }
  return {};
}

bool system_dll(const std::string &name) {
  const std::string l = lower(name);
  if (l.rfind("api-ms-win-", 0) == 0 || l.rfind("ext-ms-", 0) == 0) return true;  // API sets, resolved by Windows
  // The Visual C++ runtime may be in the system folder of a PC that has the redistributable installed, but a fresh
  // Windows does not have it: it is never counted as the system's.
  if (l.rfind("msvcp1", 0) == 0 || l.rfind("vcruntime", 0) == 0 || l.rfind("concrt", 0) == 0) return false;
#ifdef _WIN32
  wchar_t sys[MAX_PATH];
  const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
  if (!n || n >= MAX_PATH) return false;
  std::error_code ec;
  return std::filesystem::is_regular_file(std::filesystem::path(sys) / path_from_utf8(name), ec);
#else
  return false;
#endif
}

std::map<std::string, FileFacts> snapshot(const std::filesystem::path &dir) {
  std::map<std::string, FileFacts> out;
  std::error_code ec;
  for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::end(it);
       it.increment(ec)) {
    const std::u8string g = std::filesystem::relative(it->path(), dir, ec).generic_u8string();
    const std::string rel(reinterpret_cast<const char *>(g.data()), g.size());
    FileFacts f;
    if (it->is_directory(ec)) {
      f.size = -1;
    } else {
      f.size = static_cast<int64_t>(it->file_size(ec));
      f.time = static_cast<int64_t>(it->last_write_time(ec).time_since_epoch().count());
    }
    out[rel] = f;
  }
  return out;
}

#ifdef _WIN32
namespace {

// Turns this process's privilege `name` on or off. Returns whether it was on before (false when it cannot tell).
bool set_privilege(const wchar_t *name, bool on, bool *was_on) {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
  TOKEN_PRIVILEGES tp{};
  tp.PrivilegeCount = 1;
  bool ok = LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid) != 0;
  tp.Privileges[0].Attributes = on ? SE_PRIVILEGE_ENABLED : 0;
  TOKEN_PRIVILEGES before{};
  DWORD len = sizeof before;
  // AdjustTokenPrivileges succeeds without the privilege held at all; ERROR_NOT_ALL_ASSIGNED says so.
  ok = ok && AdjustTokenPrivileges(token, FALSE, &tp, sizeof before, &before, &len) &&
       GetLastError() == ERROR_SUCCESS;
  if (was_on) *was_on = ok && before.PrivilegeCount == 1 && (before.Privileges[0].Attributes & SE_PRIVILEGE_ENABLED);
  CloseHandle(token);
  return ok;
}

}  // namespace
#endif

std::string ReadOnlyFolder::lock(const std::filesystem::path &dir) {
#ifdef _WIN32
  unlock();
  for (const wchar_t *name : {L"SeBackupPrivilege", L"SeRestorePrivilege"}) {
    bool was_on = false;
    if (set_privilege(name, false, &was_on) && was_on) privileges_off_.push_back(name);
  }
  // Who this is.
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return "cannot read this user's token: " + last_error();
  DWORD len = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &len);
  std::vector<BYTE> user(len);
  const bool got = len && GetTokenInformation(token, TokenUser, user.data(), len, &len);
  CloseHandle(token);
  if (!got) return "cannot read this user: " + last_error();
  PSID sid = reinterpret_cast<TOKEN_USER *>(user.data())->User.Sid;
  // The folder's access list as it is, kept to be put back; then the same with this user refused every way of
  // writing (a file's data, a new file or folder, extended attributes), in the folder and all it holds.
  const std::wstring w = dir.wstring();
  PACL old_dacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (GetNamedSecurityInfoW(w.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &old_dacl, nullptr,
                            &sd) != ERROR_SUCCESS)
    return "cannot read the folder's access list: " + last_error();
  EXPLICIT_ACCESSW deny{};
  deny.grfAccessPermissions = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA;  // add file / add subfolder too
  deny.grfAccessMode = DENY_ACCESS;
  deny.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
  deny.Trustee.TrusteeForm = TRUSTEE_IS_SID;
  deny.Trustee.TrusteeType = TRUSTEE_IS_USER;
  deny.Trustee.ptstrName = reinterpret_cast<LPWSTR>(sid);
  PACL dacl = nullptr;
  if (SetEntriesInAclW(1, &deny, old_dacl, &dacl) != ERROR_SUCCESS) {
    LocalFree(sd);
    return "cannot make the folder's new access list: " + last_error();
  }
  const DWORD set = SetNamedSecurityInfoW(const_cast<LPWSTR>(w.c_str()), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                          nullptr, nullptr, dacl, nullptr);
  LocalFree(dacl);
  if (set != ERROR_SUCCESS) {
    LocalFree(sd);
    return "cannot set the folder's access list (error " + std::to_string(set) + ")";
  }
  dir_ = dir;
  old_sd_ = sd;
  old_dacl_ = old_dacl;
  return {};
#else
  (void)dir;
  return "a read-only folder is made on Windows only";
#endif
}

std::string ReadOnlyFolder::unlock() {
#ifdef _WIN32
  for (const std::wstring &name : privileges_off_) set_privilege(name.c_str(), true, nullptr);
  privileges_off_.clear();
  if (!old_sd_) return {};
  const std::wstring w = dir_.wstring();
  const DWORD set = SetNamedSecurityInfoW(const_cast<LPWSTR>(w.c_str()), SE_FILE_OBJECT,
                                          DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                                          nullptr, static_cast<PACL>(old_dacl_), nullptr);
  LocalFree(old_sd_);
  old_sd_ = old_dacl_ = nullptr;
  if (set != ERROR_SUCCESS) return "cannot put back the folder's access list (error " + std::to_string(set) + ")";
#endif
  return {};
}

int run_program(const std::filesystem::path &exe, const std::vector<std::string> &args,
                const std::filesystem::path &cwd, const std::vector<std::pair<std::string, std::string>> &env,
                int seconds, std::string &error) {
#ifdef _WIN32
  std::wstring line = quoted(exe.wstring());
  for (const std::string &a : args) line += L" " + quoted(wide(a));
  // This process's environment, without the variables `env` gives, then those; sorted by name as Windows keeps it.
  std::vector<std::wstring> vars;
  if (wchar_t *block = GetEnvironmentStringsW()) {
    for (const wchar_t *p = block; *p; p += wcslen(p) + 1) {
      const std::wstring v = p;
      const size_t eq = v.find(L'=', 1);
      const std::wstring name = eq == std::wstring::npos ? v : v.substr(0, eq);
      bool replaced = false;
      for (const auto &[k, val] : env) replaced = replaced || _wcsicmp(name.c_str(), wide(k).c_str()) == 0;
      if (!replaced) vars.push_back(v);
    }
    FreeEnvironmentStringsW(block);
  }
  for (const auto &[k, v] : env)
    if (!v.empty()) vars.push_back(wide(k) + L"=" + wide(v));
  std::stable_sort(vars.begin(), vars.end(), [](const std::wstring &a, const std::wstring &b) {
    return _wcsicmp(a.substr(0, a.find(L'=', 1)).c_str(), b.substr(0, b.find(L'=', 1)).c_str()) < 0;
  });
  std::wstring block;
  for (const std::wstring &v : vars) block += v + L'\0';
  block += L'\0';
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  const std::wstring dir = cwd.wstring();
  if (!CreateProcessW(exe.wstring().c_str(), line.data(), nullptr, nullptr, FALSE,
                      CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, block.data(),
                      dir.c_str(), &si, &pi)) {
    error = "cannot start " + path_to_utf8(exe) + ": " + last_error();
    return -1;
  }
  CloseHandle(pi.hThread);
  int code = -1;
  if (WaitForSingleObject(pi.hProcess, static_cast<DWORD>(seconds) * 1000) == WAIT_OBJECT_0) {
    DWORD c = 0;
    GetExitCodeProcess(pi.hProcess, &c);
    code = static_cast<int>(c);
  } else {
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 10000);
    error = "it did not end within " + std::to_string(seconds) + " s";
  }
  CloseHandle(pi.hProcess);
  return code;
#else
  // Everything the child needs is made before fork: between fork and exec only async-signal-safe calls are made.
  std::vector<std::string> argv_s = {path_to_utf8(exe)}, env_s;
  argv_s.insert(argv_s.end(), args.begin(), args.end());
  for (char **p = environ; p && *p; ++p) {
    const std::string v = *p;
    const std::string name = v.substr(0, v.find('='));
    bool replaced = false;
    for (const auto &kv : env) replaced = replaced || kv.first == name;
    if (!replaced) env_s.push_back(v);
  }
  for (const auto &[k, v] : env)
    if (!v.empty()) env_s.push_back(k + "=" + v);
  std::vector<char *> argv, envp;
  for (std::string &s : argv_s) argv.push_back(s.data());
  for (std::string &s : env_s) envp.push_back(s.data());
  argv.push_back(nullptr);
  envp.push_back(nullptr);
  const std::string dir = path_to_utf8(cwd), file = argv_s[0];
  const pid_t pid = fork();
  if (pid < 0) {
    error = "cannot start " + file + ": " + std::strerror(errno);
    return -1;
  }
  if (pid == 0) {
    if (chdir(dir.c_str()) != 0) _exit(126);
    const int niced = nice(10);  // below normal, as on Windows; it runs anyway if that cannot be had
    (void)niced;
    execve(file.c_str(), argv.data(), envp.data());
    _exit(127);
  }
  int status = 0;
  for (int waited_ms = 0;; waited_ms += 10) {
    const pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == pid) break;
    if (r < 0) {
      error = std::string("cannot wait for it: ") + std::strerror(errno);
      return -1;
    }
    if (waited_ms >= seconds * 1000) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      error = "it did not end within " + std::to_string(seconds) + " s";
      return -1;
    }
    usleep(10000);
  }
  if (WIFEXITED(status)) {
    const int code = WEXITSTATUS(status);
    if (code == 126) error = "it could not go into " + dir;
    if (code == 127) error = "cannot start " + file;
    return code;
  }
  error = "it ended on signal " + std::to_string(WIFSIGNALED(status) ? WTERMSIG(status) : 0);
  return -1;
#endif
}

int program_output(const std::filesystem::path &exe, const std::vector<std::string> &args, int seconds,
                   std::string &output, std::string &error) {
  output.clear();
#ifdef _WIN32
  (void)exe, (void)args, (void)seconds;
  error = "no tool of the system is asked on Windows";
  return -1;
#else
  std::vector<std::string> argv_s = {path_to_utf8(exe)};
  argv_s.insert(argv_s.end(), args.begin(), args.end());
  std::vector<char *> argv;
  for (std::string &s : argv_s) argv.push_back(s.data());
  argv.push_back(nullptr);
  const std::string file = argv_s[0];
  int fds[2];
  if (pipe(fds) != 0) {
    error = std::string("no pipe: ") + std::strerror(errno);
    return -1;
  }
  const pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    error = "cannot start " + file + ": " + std::strerror(errno);
    return -1;
  }
  if (pid == 0) {  // only async-signal-safe calls before exec
    dup2(fds[1], 1);
    dup2(fds[1], 2);
    close(fds[0]);
    close(fds[1]);
    execv(file.c_str(), argv.data());
    _exit(127);
  }
  close(fds[1]);
  // Read until it closes its end (it ended), or the time is up.
  const uint64_t limit_ms = static_cast<uint64_t>(seconds) * 1000;
  uint64_t waited_ms = 0;
  bool timed_out = false;
  for (char chunk[4096];;) {
    pollfd in{fds[0], POLLIN, 0};
    const int ready = poll(&in, 1, 100);
    if (ready < 0 && errno != EINTR) break;
    if (ready <= 0) {
      if ((waited_ms += 100) >= limit_ms) {
        timed_out = true;
        break;
      }
      continue;
    }
    const ssize_t got = read(fds[0], chunk, sizeof chunk);
    if (got <= 0) break;
    if (output.size() < (1u << 20)) output.append(chunk, static_cast<size_t>(got));
  }
  close(fds[0]);
  int status = 0;
  if (timed_out) kill(pid, SIGKILL);
  pid_t r = 0;
  for (int waited = 0; (r = waitpid(pid, &status, timed_out ? 0 : WNOHANG)) == 0; waited += 10) {
    if (waited >= 10000) {  // it closed its output but goes on: ended
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      timed_out = true;
      break;
    }
    usleep(10000);
  }
  if (r < 0 && !timed_out) {
    error = std::string("cannot wait for ") + path_to_utf8(exe.filename()) + ": " + std::strerror(errno);
    return -1;
  }
  if (timed_out) {
    error = path_to_utf8(exe.filename()) + " did not end within " + std::to_string(seconds) + " s";
    return -1;
  }
  if (WIFEXITED(status)) {
    const int code = WEXITSTATUS(status);
    if (code == 127) error = "cannot start " + file;
    return code;
  }
  error = path_to_utf8(exe.filename()) + " ended on signal " + std::to_string(WIFSIGNALED(status) ? WTERMSIG(status) : 0);
  return -1;
#endif
}

std::filesystem::path this_program() {
#ifdef _WIN32
  std::wstring buf(32768, L'\0');
  const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
  buf.resize(n < buf.size() ? n : 0);
  return std::filesystem::path(buf);
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buf(size, '\0');
  if (_NSGetExecutablePath(buf.data(), &size) != 0) return {};
  std::error_code ec;
  return std::filesystem::canonical(path_from_utf8(buf.c_str()), ec);
#else
  std::error_code ec;
  return std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
}

std::vector<std::string> launcher_args(const json::Value &manifest, const std::string &game,
                                       const std::filesystem::path &install, const std::filesystem::path &data,
                                       const std::map<std::string, std::filesystem::path> &inputs) {
  std::vector<std::string> raw;
  if (const json::Value *start = manifest.get("start"))
    if (const json::Value *a = start->get("args"); a && a->is(json::Value::Type::kArray))
      for (const json::Value &v : a->array) raw.push_back(v.string);
  if (const json::Value *list = manifest.get("games"); list && list->is(json::Value::Type::kArray))
    for (const json::Value &g : list->array)
      if (g.str("id") == game)
        if (const json::Value *a = g.get("args"); a && a->is(json::Value::Type::kArray))
          for (const json::Value &v : a->array) raw.push_back(v.string);
  std::vector<std::string> out;
  for (std::string a : raw) {
    bool missing = false;
    for (size_t at = a.find("{input:"); at != std::string::npos; at = a.find("{input:", at)) {
      const size_t end = a.find('}', at);
      if (end == std::string::npos) break;
      const auto it = inputs.find(a.substr(at + 7, end - at - 7));
      if (it == inputs.end()) {
        missing = true;
        break;
      }
      const std::string path = path_to_utf8(it->second);
      a.replace(at, end - at + 1, path);
      at += path.size();
    }
    if (missing) continue;  // left out whole
    for (const auto &[token, path] : {std::pair<std::string, std::filesystem::path>{"{data}", data},
                                      std::pair<std::string, std::filesystem::path>{"{install}", install}})
      for (size_t at = a.find(token); at != std::string::npos; at = a.find(token, at)) {
        const std::string p = path_to_utf8(path);
        a.replace(at, token.size(), p);
        at += p.size();
      }
    out.push_back(a);
  }
  return out;
}

std::string read_as_program(const std::vector<std::string> &args, Options &o, std::string &line) {
  std::vector<std::string> keep = {"RoseGarden.exe"};
  keep.insert(keep.end(), args.begin(), args.end());
  std::vector<char *> argv;
  for (std::string &s : keep) argv.push_back(s.data());
  for (const std::string &a : args) line += (line.empty() ? "" : " ") + a;
  return parse_options(static_cast<int>(argv.size()), argv.data(), o);
}

std::vector<std::string> manifest_problems(const json::Value &m) {
  using T = json::Value::Type;
  std::vector<std::string> out;
  if (m.get("game")) out.push_back("it has the top-level `game`, which the launcher no longer wants (an input instead)");
  // The program it starts, one entry for each release: the Windows zip's RoseGarden.exe first, then the Mac zips'
  // RoseGarden.app, then the Linux AppImage (an .AppImage entry finds it under any name), then the Linux tarball's
  // RoseGarden. Each release's own files decide which the launcher runs (launcher_program): the self-test's release
  // step checks that on them.
  std::vector<std::string> programs;
  if (const json::Value *start = m.get("start"); start && start->get("program"))
    for (const json::Value &p : start->get("program")->array) programs.push_back(p.string);
  const std::vector<std::string> zip = {"RoseGarden.exe"}, tarball = {"RoseGarden"};
  if (programs.empty() || programs[0] != "RoseGarden.exe")
    out.push_back("start.program does not name RoseGarden.exe first");
  if (launcher_program(m, zip, true, false) != "RoseGarden.exe")
    out.push_back("start.program would not run RoseGarden.exe from the Windows zip");
  if (launcher_program(m, tarball, false, false) != "RoseGarden")
    out.push_back("start.program would not run RoseGarden from the Linux tarball");
  if (const std::string a = lower(launcher_program(m, {}, false, true)); a.size() < 9 || a.substr(a.size() - 9) != ".appimage")
    out.push_back("start.program names no .AppImage entry for the Linux AppImage");
  // The Mac zips: the app, which the launcher's guide ("Mac apps") lists before the AppImage.
  const std::vector<std::string> mac = {"RoseGarden.app/Contents/Info.plist", "RoseGarden.app/Contents/MacOS/RoseGarden",
                                        "recomplauncher.json"};
  if (launcher_program(m, mac, false, false) != "RoseGarden.app")
    out.push_back("start.program would not run RoseGarden.app from the Mac zip");
  const auto at = [&](const std::function<bool(const std::string &)> &is) {
    return std::find_if(programs.begin(), programs.end(), is) - programs.begin();
  };
  const auto app_at = at([](const std::string &p) { return p == "RoseGarden.app"; });
  const auto appimage_at = at([](const std::string &p) {
    const std::string l = lower(p);
    return l.size() > 9 && l.substr(l.size() - 9) == ".appimage";
  });
  if (app_at > appimage_at) out.push_back("start.program names RoseGarden.app after the AppImage, not before it");
  // Its inputs, by id.
  std::map<std::string, const json::Value *> inputs;
  std::map<std::string, int> listed;
  if (const json::Value *in = m.get("inputs"); in && in->is(T::kArray))
    for (const json::Value &i : in->array) inputs[i.str("id")] = &i;
  // The games: the program's own, in its order, each its own set, saves and command line.
  const json::Value *list = m.get("games");
  const auto all = games();
  if (!list || !list->is(T::kArray) || list->array.size() != all.size()) {
    out.push_back("`games` does not list the program's " + std::to_string(all.size()) + " games");
    return out;
  }
  const std::filesystem::path data = path_from_utf8("C:/Games/Rose Garden/recompdata");
  const std::filesystem::path install = path_from_utf8("C:/Games/Rose Garden");
  const auto set_of = [](const GameDesc &g) {
    return path_from_utf8("D:/MAME roms/" + std::string(g.mame_set) + ".zip");
  };
  // A `saves` list, with {data} filled in, against the paths the program itself writes: the same, in any order.
  const auto saved_paths = [&](const json::Value *saves, std::vector<std::filesystem::path> want,
                               const std::string &where) {
    std::vector<std::filesystem::path> got;
    if (saves && saves->is(T::kArray))
      for (const json::Value &v : saves->array) {
        std::string s = v.string;
        if (s.rfind("{data}/", 0) != 0) {
          out.push_back(where + ": its save \"" + s + "\" is not under {data}");
          continue;
        }
        got.push_back(path_from_utf8(s.replace(0, 6, path_to_utf8(data))).lexically_normal());
      }
    for (std::filesystem::path &w : want) {
      w = w.lexically_normal();
      const auto it = std::find(got.begin(), got.end(), w);
      if (it == got.end())
        out.push_back(where + ": its saves leave out " + path_to_utf8(w) + ", which the program writes");
      else
        got.erase(it);
    }
    for (const std::filesystem::path &g : got)
      out.push_back(where + ": its saves name " + path_to_utf8(g) + ", which the program does not keep there");
  };
  // What all the games share: the settings file.
  saved_paths(m.get("saves"), {settings_path(data)}, "the release");
  // Play on the release itself, start.args alone, as the program reads it: with every set chosen, with two of the
  // three, and with none. It names no game, gives the data folder, and exactly the sets chosen, each as its game's.
  for (size_t left_out = 0; left_out <= all.size() + 1; ++left_out) {
    std::map<std::string, std::filesystem::path> given, want;
    for (size_t i = 0; i < all.size(); ++i)
      if (i != left_out && left_out <= all.size()) {
        given["rom-" + std::string(all[i].id)] = set_of(all[i]);
        want[all[i].id] = set_of(all[i]);
      }
    Options o;
    std::string line;
    const std::string err = read_as_program(launcher_args(m, "", install, data, given), o, line);
    const std::string as = "Play on the release with " + std::to_string(given.size()) + " sets (" + line + ")";
    if (!err.empty()) {
      out.push_back(as + ": the program refuses it: " + err);
      continue;
    }
    if (o.play || o.game) out.push_back(as + ": names a game, so it would not open the game select");
    if (o.data != data) out.push_back(as + ": does not give the program the data folder");
    if (std::map<std::string, std::filesystem::path>(o.roms.begin(), o.roms.end()) != want)
      out.push_back(as + ": does not give the program exactly those sets, each as its own game's");
  }
  for (size_t i = 0; i < all.size(); ++i) {
    const GameDesc &g = all[i];
    const json::Value &e = list->array[i];
    const std::string id = e.str("id"), where = "game " + std::to_string(i + 1) + " (" + id + ")";
    if (id != g.id) {
      out.push_back(where + ": the program's game " + std::to_string(i + 1) + " is " + g.id);
      continue;
    }
    if (e.str("name") != g.title_en) out.push_back(where + ": its name is not \"" + std::string(g.title_en) + "\"");
    // Its ROM set: an input of its own, the copy Easy Setup asks for (role game, required), a zip or a folder.
    const std::string rom = "rom-" + id;
    const json::Value *gi = e.get("inputs");
    if (!gi || gi->array.size() != 1 || gi->array[0].string != rom) {
      out.push_back(where + ": its inputs are not [\"" + rom + "\"]");
    } else if (!inputs.count(rom)) {
      out.push_back(where + ": the input " + rom + " is not among `inputs`");
    } else {
      const json::Value &in = *inputs[rom];
      ++listed[rom];
      const std::string role = in.str("role", "game");
      const json::Value *opt = in.get("optional");
      if (role != "game" || (opt && opt->boolean) || in.get("shared"))
        out.push_back(rom + ": not a required input of role game, so Easy Setup would not ask for the set");
      bool zip = false, folder = false;
      if (const json::Value *f = in.get("formats"); f && f->is(T::kArray))
        for (const json::Value &fm : f->array) {
          folder = folder || fm.str("type") == "folder";
          if (const json::Value *ext = fm.get("extensions"); fm.str("type") == "file" && ext)
            for (const json::Value &x : ext->array) zip = zip || x.string == "zip";
        }
      if (!zip || !folder) out.push_back(rom + ": does not take both a zip and a folder");
      // The setup screen's words: the game and the file, then one short line.
      const std::string label = std::string(g.title_en) + " ROM set (" + g.mame_set + ".zip)";
      if (in.str("label") != label) out.push_back(rom + ": its label is not \"" + label + "\"");
      if (const std::string help = in.str("help"); help.empty() || help.size() > 40)
        out.push_back(rom + ": its help is not one short line");
    }
    // Its saves: the folders where the program keeps the game's EEPROM and its replays.
    saved_paths(e.get("saves"), {eeprom_path(data, id).parent_path(), replays_dir(data, id)}, where);
    // A file reaches the program as one argument with its flag, so a file not chosen leaves no flag hanging.
    for (const json::Value *a : {m.get("start") ? m.get("start")->get("args") : nullptr, e.get("args")})
      if (a)
        for (const json::Value &v : a->array)
          if (const size_t at = v.string.find("{input:"); at != std::string::npos &&
                                                         (v.string.rfind("--", 0) != 0 || v.string.find('=') > at))
            out.push_back(where + ": the argument \"" + v.string + "\" does not carry its flag with the file");
    // Its tile's Play, as the program reads it: with the set chosen, and with it left out.
    const std::filesystem::path set = set_of(g);
    for (const bool chosen : {true, false}) {
      std::map<std::string, std::filesystem::path> given;
      if (chosen) given[rom] = set;
      Options o;
      std::string line;
      const std::string err = read_as_program(launcher_args(m, id, install, data, given), o, line);
      const std::string as = where + (chosen ? ", with its set" : ", with no set chosen") + " (" + line + ")";
      if (!err.empty()) {
        out.push_back(as + ": the program refuses it: " + err);
        continue;
      }
      if (!o.play || *o.play != id) out.push_back(as + ": does not open the program at " + id);
      if (o.data != data) out.push_back(as + ": does not give the program the data folder");
      if (o.game) out.push_back(as + ": gives --game, which names no game of the pack");
      const auto r = o.roms.find(id);
      if (chosen && (o.roms.size() != 1 || r == o.roms.end() || r->second != set))
        out.push_back(as + ": does not give the program the set as " + id + "'s");
      if (!chosen && !o.roms.empty()) out.push_back(as + ": still gives a set");
    }
  }
  for (const auto &[id, in] : inputs)
    if (listed[id] != 1) out.push_back("the input " + id + " is not one game's own (Easy Setup would ask for it on every game)");
  return out;
}

}  // namespace rg
