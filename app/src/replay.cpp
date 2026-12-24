#include "replay.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>

#include "file_replace.h"
#include "miniz.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

using B = ibara::Button;

constexpr const char *kButtonNames[kButtons] = {
    "coin1", "coin2", "start1", "start2", "service1", "test",
    "p1_up", "p1_down", "p1_left", "p1_right", "p1_b1", "p1_b2", "p1_b3", "p1_b4",
    "p2_up", "p2_down", "p2_left", "p2_right", "p2_b1", "p2_b2", "p2_b3", "p2_b4",
};

std::string read_file(const std::filesystem::path &p, bool &ok) {
  std::ifstream in(p, std::ios::binary);
  ok = static_cast<bool>(in);
  return ok ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

std::string write_file(const std::filesystem::path &path, const void *data, size_t size) {
  std::filesystem::path temp = path;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
    out.close();
    if (!out) return format(tr(S::kIoCannotWrite), {path_to_utf8(temp)});
  }
  std::error_code ec;
  replace_file(temp, path, ec);
  if (ec) return format(tr(S::kIoCannotReplace), {path_to_utf8(path), ec.message()});
  return {};
}

std::string quoted(const std::string &s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n' || c == '\r') continue;
    out += c;
  }
  return out + "\"";
}

// A `key = value` line's value: a quoted string unquoted, else the text as it is.
std::string unquoted(std::string v) {
  while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.pop_back();
  if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
    std::string out;
    for (size_t i = 1; i + 1 < v.size(); ++i) {
      if (v[i] == '\\' && i + 2 < v.size()) ++i;
      out += v[i];
    }
    return out;
  }
  return v;
}

template <typename T>
bool number(const std::string &s, T &out, int base = 10) {
  const char *b = s.data(), *e = s.data() + s.size();
  if (base == 16 && s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) b += 2;
  const auto [p, ec] = std::from_chars(b, e, out, base);
  return ec == std::errc() && p == e;
}

std::string clock_text(const ibara::RtcTime &t) {
  char s[40];
  std::snprintf(s, sizeof s, "%04d-%02d-%02dT%02d:%02d:%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
  return s;
}

bool parse_clock(const std::string &s, ibara::RtcTime &t) {
  return std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &t.year, &t.month, &t.day, &t.hour, &t.minute, &t.second) == 6 &&
         t.month >= 1 && t.month <= 12 && t.day >= 1 && t.day <= 31 && t.hour >= 0 && t.hour < 24 && t.minute >= 0 &&
         t.minute < 60 && t.second >= 0 && t.second < 60;
}

// `pokes`'s value: FRAME:ADDRESS:BYTES separated by spaces, in frame order, each inside work RAM.
bool parse_pokes(const std::string &v, std::vector<ReplayPoke> &out) {
  out.clear();
  std::istringstream in(v);
  for (std::string item; in >> item;) {
    const size_t a = item.find(':'), b = item.find(':', a == std::string::npos ? a : a + 1);
    if (a == std::string::npos || b == std::string::npos) return false;
    ReplayPoke p;
    const std::string bytes = item.substr(b + 1);
    if (!number(item.substr(0, a), p.frame) || p.frame == 0 || !number(item.substr(a + 1, b - a - 1), p.address, 16) ||
        bytes.empty() || bytes.size() % 2 != 0)
      return false;
    for (size_t i = 0; i < bytes.size(); i += 2) {
      uint8_t byte = 0;
      if (!number(bytes.substr(i, 2), byte, 16)) return false;
      p.bytes.push_back(byte);
    }
    if (p.address < ibara::Machine::kWorkRamBase ||
        p.address - ibara::Machine::kWorkRamBase + p.bytes.size() > ibara::Machine::kWorkRamSize)
      return false;
    if (!out.empty() && p.frame < out.back().frame) return false;
    out.push_back(std::move(p));
  }
  return true;
}

// The PNG the replay's picture is kept in, as miniz writes it: 8-bit RGB, rows unfiltered.
bool decode_own_png(const std::string &png, std::vector<uint32_t> &out, int want_w, int want_h) {
  auto be32 = [&](size_t at) {
    return (uint32_t{static_cast<uint8_t>(png[at])} << 24) | (uint32_t{static_cast<uint8_t>(png[at + 1])} << 16) |
           (uint32_t{static_cast<uint8_t>(png[at + 2])} << 8) | static_cast<uint8_t>(png[at + 3]);
  };
  if (png.size() < 33 || png.compare(1, 3, "PNG") != 0) return false;
  std::string idat;
  int w = 0, h = 0;
  for (size_t at = 8; at + 8 <= png.size();) {
    const uint32_t len = be32(at);
    const std::string type = png.substr(at + 4, 4);
    if (at + 12 + len > png.size()) return false;
    if (type == "IHDR") {
      w = static_cast<int>(be32(at + 8));
      h = static_cast<int>(be32(at + 12));
      if (png[at + 16] != 8 || png[at + 17] != 2 || png[at + 20] != 0) return false;  // 8-bit RGB, not interlaced
    } else if (type == "IDAT") {
      idat += png.substr(at + 8, len);
    }
    at += 12 + len;
  }
  if (w != want_w || h != want_h || idat.empty()) return false;
  size_t raw_len = 0;
  void *raw = tinfl_decompress_mem_to_heap(idat.data(), idat.size(), &raw_len, TINFL_FLAG_PARSE_ZLIB_HEADER);
  if (!raw) return false;
  const auto *p = static_cast<const uint8_t *>(raw);
  const size_t row = static_cast<size_t>(w) * 3 + 1;
  bool ok = raw_len == row * static_cast<size_t>(h);
  out.assign(static_cast<size_t>(w) * h, 0);
  for (int y = 0; ok && y < h; ++y) {
    const uint8_t *r = p + row * static_cast<size_t>(y);
    if (r[0] != 0) {
      ok = false;
      break;
    }
    for (int x = 0; x < w; ++x)
      out[static_cast<size_t>(y) * w + x] = (uint32_t{r[1 + x * 3]} << 16) | (uint32_t{r[2 + x * 3]} << 8) | r[3 + x * 3];
  }
  mz_free(raw);
  return ok;
}

}  // namespace

void Replay::begin(const std::string &game_id, const ibara::RtcTime &power_on, const Eeprom &e) {
  *this = Replay{};
  game = game_id;
  clock = power_on;
  eeprom = e;
}

void Replay::note(const ibara::Machine &m) {
  const uint64_t f = m.frame() + 1;
  for (int i = 0; i < kButtons; ++i) {
    const auto b = static_cast<B>(i);
    const bool down = m.button(b);
    uint64_t &at = down_at[static_cast<size_t>(i)];
    if (down && !at) {
      at = f;
      if (b == B::coin1 || b == B::coin2 || b == B::start1 || b == B::start2 || b == B::service1) credit = true;
    } else if (!down && at) {
      inputs.push_back({at, b, f - at});
      at = 0;
    }
  }
  frames = f;
}

std::vector<ReplayInput> Replay::events() const {
  std::vector<ReplayInput> all = inputs;
  for (int i = 0; i < kButtons; ++i)
    if (const uint64_t at = down_at[static_cast<size_t>(i)])
      all.push_back({at, static_cast<B>(i), frames + 1 - at});
  std::stable_sort(all.begin(), all.end(), [](const ReplayInput &a, const ReplayInput &b) {
    return a.frame != b.frame ? a.frame < b.frame : a.button < b.button;
  });
  return all;
}

double Replay::seconds() const { return static_cast<double>(frames) / 60.024; }

std::string replay_text(const Replay &r, bool open) {
  std::ostringstream o;
  o << "# Rose Garden replay: the board's inputs from power-on, as a scenario's [[input]] events (frame, button,\n"
       "# hold), with the clock and the EEPROM it started from. Played on the same ROM set it reproduces the run.\n";
  o << "game = " << quoted(r.game) << "\n";
  o << "frames = " << r.frames << "\n";
  o << "clock = " << quoted(clock_text(r.clock)) << "\n";
  o << "clock_day_of_week = " << r.clock.day_of_week << "\n";
  o << "casual = " << (r.casual ? "true" : "false") << "\n";
  o << "credit = " << (r.credit ? "true" : "false") << "\n";
  // cache: the CPU's cache timing (Settings, Game); interpreter: MAME's interpreter's.
  o << "cpu_timing = " << (r.cpu_timing == ibara::Machine::CpuTiming::cache ? "\"cache\"" : "\"interpreter\"") << "\n";
  if (!r.practice.empty()) o << "practice = " << quoted(r.practice) << "\n";
  if (!r.pokes.empty()) {
    // A practice credit's writes to work RAM, each FRAME:ADDRESS:BYTES (hexadecimal address and bytes).
    std::string text;
    for (const ReplayPoke &p : r.pokes) {
      char head[48];
      std::snprintf(head, sizeof head, "%s%llu:%08X:", text.empty() ? "" : " ",
                    static_cast<unsigned long long>(p.frame), p.address);
      text += head;
      for (const uint8_t b : p.bytes) {
        char h[4];
        std::snprintf(h, sizeof h, "%02X", b);
        text += h;
      }
    }
    o << "pokes = " << quoted(text) << "\n";
  }
  if (!r.recorded.empty()) o << "recorded = " << quoted(r.recorded) << "\n";
  if (!r.stage.empty()) o << "stage = " << quoted(r.stage) << "\n";
  if (r.score >= 0) o << "score = " << r.score << "\n";
  char crc[16];
  std::snprintf(crc, sizeof crc, "0x%08x", r.end_ram);
  o << "end_ram_crc = " << quoted(crc) << "\n";
  std::snprintf(crc, sizeof crc, "0x%08x", r.end_picture);
  o << "end_picture_crc = " << quoted(crc) << "\n";
  std::string hex;
  hex.reserve(r.eeprom.size() * 4);
  for (const uint16_t w : r.eeprom) {
    char h[8];
    std::snprintf(h, sizeof h, "%04x", w);
    hex += h;
  }
  o << "eeprom = " << quoted(hex) << "\n";
  std::vector<ReplayInput> all = r.inputs;
  for (int i = 0; i < kButtons; ++i)
    if (const uint64_t at = r.down_at[static_cast<size_t>(i)])
      all.push_back({at, static_cast<B>(i), open ? 0 : r.frames + 1 - at});
  std::stable_sort(all.begin(), all.end(), [](const ReplayInput &a, const ReplayInput &b) {
    return a.frame != b.frame ? a.frame < b.frame : a.button < b.button;
  });
  for (const ReplayInput &in : all)
    o << "[[input]]\nframe = " << in.frame << "\nbutton = \"" << kButtonNames[static_cast<int>(in.button)]
      << "\"\nhold = " << in.hold << "\n";
  return o.str();
}

std::string parse_replay(const std::string &text, Replay &out, bool head_only) {
  out = Replay{};
  std::istringstream in(text);
  std::string line;
  bool in_input = false, have_clock = false, have_eeprom = false;
  ReplayInput cur;
  int fields = 0;
  auto finish_input = [&]() -> std::string {
    if (!in_input) return {};
    if (fields != 7) return tr(S::kReplayInputIncomplete);
    if (cur.frame == 0) return tr(S::kReplayInputAtZero);
    if (cur.hold == 0) {
      out.down_at[static_cast<size_t>(cur.button)] = cur.frame;
    } else {
      out.inputs.push_back(cur);
    }
    return {};
  };
  for (int n = 1; std::getline(in, line); ++n) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t start = line.find_first_not_of(" \t");
    if (start == std::string::npos || line[start] == '#') continue;
    if (line.compare(start, 9, "[[input]]") == 0) {
      if (std::string e = finish_input(); !e.empty()) return e;
      if (head_only) break;
      in_input = true;
      cur = ReplayInput{};
      fields = 0;
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) return format(tr(S::kReplayLineNotPair), {std::to_string(n)});
    std::string key = line.substr(start, eq - start);
    while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
    const std::string v = unquoted(line.substr(line.find_first_not_of(" \t", eq + 1) == std::string::npos
                                                   ? line.size()
                                                   : line.find_first_not_of(" \t", eq + 1)));
    bool ok = true;
    if (in_input) {
      if (key == "frame") {
        ok = number(v, cur.frame);
        fields |= 1;
      } else if (key == "button") {
        const auto b = ibara::button_from_name(v);
        ok = b.has_value();
        if (b) cur.button = *b;
        fields |= 2;
      } else if (key == "hold") {
        ok = number(v, cur.hold);
        fields |= 4;
      }
    } else if (key == "game") {
      out.game = v;
    } else if (key == "frames") {
      ok = number(v, out.frames);
    } else if (key == "clock") {
      ok = have_clock = parse_clock(v, out.clock);
    } else if (key == "clock_day_of_week") {
      ok = number(v, out.clock.day_of_week) && out.clock.day_of_week >= 1 && out.clock.day_of_week <= 7;
    } else if (key == "casual") {
      out.casual = v == "true";
    } else if (key == "credit") {
      out.credit = v == "true";
    } else if (key == "cpu_timing") {
      ok = v == "cache" || v == "interpreter";
      out.cpu_timing = v == "cache" ? ibara::Machine::CpuTiming::cache : ibara::Machine::CpuTiming::interpreter;
    } else if (key == "practice") {
      out.practice = v;
    } else if (key == "pokes") {
      ok = parse_pokes(v, out.pokes);
    } else if (key == "recorded") {
      out.recorded = v;
    } else if (key == "stage") {
      out.stage = v;
    } else if (key == "score") {
      ok = number(v, out.score);
    } else if (key == "end_ram_crc") {
      ok = number(v, out.end_ram, 16);
    } else if (key == "end_picture_crc") {
      ok = number(v, out.end_picture, 16);
    } else if (key == "eeprom") {
      ok = v.size() == out.eeprom.size() * 4;
      for (size_t i = 0; ok && i < out.eeprom.size(); ++i) ok = number(v.substr(i * 4, 4), out.eeprom[i], 16);
      have_eeprom = ok;
    }
    if (!ok) return format(tr(S::kReplayLineBadValue), {std::to_string(n), line});
  }
  if (!head_only)
    if (std::string e = finish_input(); !e.empty()) return e;
  if (out.game.empty() || !have_clock || !have_eeprom || out.frames == 0) return tr(S::kReplayHeadIncomplete);
  for (const ReplayInput &i : out.inputs)
    if (i.frame > out.frames + 1) return tr(S::kReplayInputPastEnd);
  return {};
}

void apply_poke(ibara::Machine &m, const ReplayPoke &p) {
  for (size_t i = 0; i < p.bytes.size(); ++i) m.poke_work_ram(p.address + static_cast<uint32_t>(i), p.bytes[i]);
}

ReplayPlayer::ReplayPlayer(const Replay &r) : pokes_(r.pokes), frames_(r.frames) {
  for (const ReplayInput &in : r.events()) {
    edges_.push_back({in.frame, in.button, true});
    edges_.push_back({in.frame + in.hold, in.button, false});
  }
  // By frame; at one frame, a let-go before a press, so a button pressed again at once stays down.
  std::stable_sort(edges_.begin(), edges_.end(), [](const Edge &a, const Edge &b) {
    return a.frame != b.frame ? a.frame < b.frame : (!a.down && b.down);
  });
}

void ReplayPlayer::apply(ibara::Machine &m) {
  const uint64_t f = m.frame() + 1;
  for (; next_ < edges_.size() && edges_[next_].frame <= f; ++next_) m.set_button(edges_[next_].button, edges_[next_].down);
  for (; next_poke_ < pokes_.size() && pokes_[next_poke_].frame <= f; ++next_poke_) apply_poke(m, pokes_[next_poke_]);
}

void ReplayPlayer::seek(uint64_t frame) {
  next_ = static_cast<size_t>(std::upper_bound(edges_.begin(), edges_.end(), frame,
                                               [](uint64_t f, const Edge &e) { return f < e.frame; }) -
                              edges_.begin());
}

std::filesystem::path replays_dir(const std::filesystem::path &data_dir, const std::string &game_id) {
  return game_dir(data_dir, game_id) / "replays";
}

std::vector<ReplayEntry> list_replays(const std::filesystem::path &dir) {
  std::vector<ReplayEntry> out;
  std::error_code ec;
  for (const auto &f : std::filesystem::directory_iterator(dir, ec)) {
    if (f.path().extension() != ".toml") continue;
    ReplayEntry e;
    e.file = f.path();
    bool ok = false;
    // The head only: the inputs follow it.
    std::ifstream in(f.path(), std::ios::binary);
    std::string head;
    for (std::string line; std::getline(in, line);) {
      if (line.rfind("[[input]]", 0) == 0) break;
      head += line + "\n";
      ok = true;
    }
    e.problem = ok ? parse_replay(head, e.head, true) : std::string(tr(S::kIoCannotRead));
    out.push_back(std::move(e));
  }
  std::sort(out.begin(), out.end(), [](const ReplayEntry &a, const ReplayEntry &b) {
    return a.head.recorded != b.head.recorded ? a.head.recorded > b.head.recorded : a.file > b.file;
  });
  return out;
}

std::string save_replay(const std::filesystem::path &dir, const Replay &r, const std::vector<uint32_t> &upright,
                        std::filesystem::path &written) {
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) return format(tr(S::kIoCannotMakeFolder), {path_to_utf8(dir), ec.message()});
  // <game>-YYYYMMDD-HHMMSS from the time it was recorded; a second one in the same second gets a number.
  std::string stamp = r.game + "-";
  for (const char c : r.recorded)
    if (c >= '0' && c <= '9') stamp += c;
  if (stamp.size() > r.game.size() + 9) stamp.insert(r.game.size() + 9, "-");
  std::string base = stamp;
  for (int n = 2; std::filesystem::exists(dir / (base + ".toml"), ec); ++n) base = stamp + "-" + std::to_string(n);
  written = dir / (base + ".toml");
  const std::string text = replay_text(r, false);
  if (std::string e = write_file(written, text.data(), text.size()); !e.empty()) return e;
  if (upright.size() == static_cast<size_t>(240) * 320) {
    std::vector<uint8_t> rgb(upright.size() * 3);
    for (size_t i = 0; i < upright.size(); ++i) {
      rgb[i * 3 + 0] = static_cast<uint8_t>(upright[i] >> 16);
      rgb[i * 3 + 1] = static_cast<uint8_t>(upright[i] >> 8);
      rgb[i * 3 + 2] = static_cast<uint8_t>(upright[i]);
    }
    size_t size = 0;
    void *png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), 240, 320, 3, &size, 6, MZ_FALSE);
    if (png) {
      write_file(dir / (base + ".png"), png, size);  // the picture is a nicety: the replay stands without it
      mz_free(png);
    }
  }
  return {};
}

std::string load_replay(const std::filesystem::path &file, Replay &out) {
  bool ok = false;
  const std::string text = read_file(file, ok);
  if (!ok) return tr(S::kReplayUnreadable);
  return parse_replay(text, out, false);
}

bool load_replay_picture(const std::filesystem::path &replay_file, std::vector<uint32_t> &upright) {
  std::filesystem::path png = replay_file;
  png.replace_extension(".png");
  bool ok = false;
  const std::string bytes = read_file(png, ok);
  return ok && decode_own_png(bytes, upright, 240, 320);
}

void delete_replay(const std::filesystem::path &replay_file) {
  std::error_code ec;
  std::filesystem::path png = replay_file;
  png.replace_extension(".png");
  std::filesystem::path moments = replay_file;
  moments.replace_extension(".moments");  // replay_seek.h's moments_file
  std::filesystem::remove(replay_file, ec);
  std::filesystem::remove(png, ec);
  std::filesystem::remove(moments, ec);
  std::filesystem::path rank = replay_file;  // its rank story (rank_story.h)
  rank.replace_extension(".rank");
  std::filesystem::remove(rank, ec);
  rank.replace_extension(".marks");  // the credit's marks beside it (rank_view.h)
  std::filesystem::remove(rank, ec);
  // Its ghost's track, kept beside it (ghost.h).
  std::filesystem::path ghost = replay_file;
  ghost.replace_extension(".ghost");
  std::filesystem::remove(ghost, ec);
  // A challenge's proof beside it (challenge.h, proof_file): `{replay}.challenge`.
  std::filesystem::path proof = replay_file;
  proof += ".challenge";
  std::filesystem::remove(proof, ec);
}

std::string local_time_now() {
  SDL_Time now = 0;
  SDL_DateTime t{};
  SDL_GetCurrentTime(&now);
  SDL_TimeToDateTime(now, &t, true);
  char s[40];
  std::snprintf(s, sizeof s, "%04d-%02d-%02dT%02d:%02d:%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
  return s;
}

std::string shown_time(const std::string &iso) {
  const std::string date = shown_date(iso), clock = shown_clock(iso);
  return clock.empty() ? date : date + "  " + clock;
}

std::string shown_date(const std::string &iso) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
  if (std::sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 5 || mo < 1 || mo > 12) return iso;
  // The month's name is the language's twelfth of its list; the date as the language writes it: {1} the year, {2}
  // the month, {3} the day.
  std::vector<std::string> months;
  const std::string names = tr(S::kMonths);
  for (size_t at = 0; at < names.size();) {
    size_t end = names.find(' ', at);
    if (end == std::string::npos) end = names.size();
    if (end > at) months.push_back(names.substr(at, end - at));
    at = end + 1;
  }
  const std::string month = months.size() == 12 ? months[static_cast<size_t>(mo - 1)] : std::to_string(mo);
  return format(tr(S::kDateFormat), {std::to_string(y), month, std::to_string(d)});
}

std::string shown_clock(const std::string &iso) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  if (std::sscanf(iso.c_str(), "%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) < 5) return {};
  char out[16];
  std::snprintf(out, sizeof out, "%02d:%02d", h, mi);
  return out;
}

std::string shown_length(double seconds) {
  const auto t = static_cast<long long>(seconds);
  char out[32];
  if (t >= 3600)
    std::snprintf(out, sizeof out, "%lld:%02lld:%02lld", t / 3600, (t / 60) % 60, t % 60);
  else
    std::snprintf(out, sizeof out, "%lld:%02lld", t / 60, t % 60);
  return out;
}

std::string shown_score(long long score) {
  std::string digits = std::to_string(score < 0 ? 0 : score), out;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i && (digits.size() - i) % 3 == 0) out += ',';
    out += digits[i];
  }
  return out;
}

}  // namespace rg
