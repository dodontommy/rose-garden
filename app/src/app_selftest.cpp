// --selftest OUT: the program drives itself through its real loop with synthetic input (keys pushed as SDL events,
// a virtual SDL gamepad), takes a picture of each screen at the size a 1920 x 1080 display shows, and writes
// OUT/selftest.json (format in tools/ibtools/smoke.py). Each step reports ok only for something it checked.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string_view>

#include "app.h"
#include "miniz.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

// The run follows scenarios/coin-start.toml: power on, wait out the loading screen, coin, start, fire.
constexpr uint64_t kBootShotFrame = 600;  // the game first draws at the end of frame 537 (findings.md)
constexpr uint64_t kCoinFrame = 1500;
constexpr uint64_t kStartFrame = 1560;
constexpr uint64_t kSoundCheckFrame = 1800;
constexpr uint64_t kPlayShotFrame = 2400;

std::string json_text(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char b[8];
          std::snprintf(b, sizeof b, "\\u%04x", c);
          out += b;
        } else {
          out += c;
        }
    }
  }
  return out + "\"";
}

size_t distinct_colours(const uint32_t *px, size_t n, size_t stop_at) {
  std::set<uint32_t> seen;
  for (size_t i = 0; i < n && seen.size() < stop_at; ++i) seen.insert(px[i] & 0xffffff);
  return seen.size();
}

// What the game's on-screen text objects say. The game keeps each text it shows (the stage name, CREDIT, the
// players' scores, TOP) in work RAM one character per 32-bit word, in the word's low byte (docs/notes/findings.md).
struct HudText {
  bool found = false;
  std::string around;  // the characters near the stage name, for the note
  long long score1 = -1;
  int credit = -1;
};

HudText read_hud(const std::vector<uint8_t> &ram, std::string_view stage) {
  HudText hud;
  for (size_t phase = 0; phase < 4 && !hud.found; ++phase) {
    std::string cells;
    cells.reserve(ram.size() / 4);
    for (size_t a = phase; a < ram.size(); a += 4) cells.push_back(static_cast<char>(ram[a]));
    const size_t at = cells.find(stage);
    if (at == std::string::npos) continue;
    hud.found = true;
    const size_t lo = at > 400 ? at - 400 : 0, hi = std::min(cells.size(), at + 400);
    std::string near;
    for (size_t i = lo; i < hi; ++i) {
      const unsigned char c = static_cast<unsigned char>(cells[i]);
      near.push_back(c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '|');
    }
    auto number_after = [&](std::string_view label) -> long long {
      const size_t p = near.find(label);
      if (p == std::string::npos) return -1;
      size_t i = p + label.size();
      while (i < near.size() && near[i] == ' ') ++i;
      if (i >= near.size() || near[i] < '0' || near[i] > '9') return -1;
      return std::strtoll(near.c_str() + i, nullptr, 10);
    };
    hud.score1 = number_after("1P");
    hud.credit = static_cast<int>(number_after("CREDIT"));
    std::string squeezed;
    for (const char c : near)
      if (!(c == '|' && !squeezed.empty() && squeezed.back() == '|') && !(c == ' ' && !squeezed.empty() &&
                                                                          squeezed.back() == ' '))
        squeezed.push_back(c);
    hud.around = squeezed;
  }
  return hud;
}

void push_key(SDL_Window *window, SDL_Scancode sc, bool down) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.timestamp = SDL_GetTicksNS();
  e.key.windowID = SDL_GetWindowID(window);
  e.key.scancode = sc;
  e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
  e.key.down = down;
  SDL_PushEvent(&e);
}

// A coarse picture (cells x cells blocks, averaged), to compare a picture as drawn with what it should show.
std::vector<float> blocks(const std::vector<uint8_t> &rgb, int stride_w, int x0, int y0, int w, int h, int bx,
                          int by) {
  std::vector<float> out(static_cast<size_t>(bx) * by * 3, 0.0f);
  std::vector<int> count(static_cast<size_t>(bx) * by, 0);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const size_t cell = static_cast<size_t>(y * by / h) * bx + static_cast<size_t>(x * bx / w);
      const uint8_t *p = &rgb[(static_cast<size_t>(y0 + y) * stride_w + (x0 + x)) * 3];
      for (int c = 0; c < 3; ++c) out[cell * 3 + c] += p[c];
      ++count[cell];
    }
  for (size_t i = 0; i < count.size(); ++i)
    for (int c = 0; c < 3; ++c) out[i * 3 + c] /= static_cast<float>(std::max(1, count[i]));
  return out;
}

float mean_abs_diff(const std::vector<float> &a, const std::vector<float> &b) {
  double sum = 0;
  for (size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b[i]);
  return static_cast<float>(sum / static_cast<double>(a.size()));
}

}  // namespace

bool App::read_canvas(std::vector<uint8_t> &rgb, int &w, int &h) {
  SDL_SetRenderTarget(renderer_, canvas_);
  SDL_Surface *got = SDL_RenderReadPixels(renderer_, nullptr);
  if (!got) return false;
  SDL_Surface *conv = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGB24);
  SDL_DestroySurface(got);
  if (!conv) return false;
  w = conv->w;
  h = conv->h;
  rgb.resize(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y)
    std::copy_n(static_cast<const uint8_t *>(conv->pixels) + static_cast<size_t>(y) * conv->pitch,
                static_cast<size_t>(w) * 3, rgb.data() + static_cast<size_t>(y) * w * 3);
  SDL_DestroySurface(conv);
  return true;
}

bool App::write_png(const std::filesystem::path &path, const std::vector<uint8_t> &rgb, int w, int h) {
  size_t size = 0;
  void *png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), w, h, 3, &size, 6, MZ_FALSE);
  if (!png) return false;
  std::ofstream out(path, std::ios::binary);
  out.write(static_cast<const char *>(png), static_cast<std::streamsize>(size));
  mz_free(png);
  out.close();
  return static_cast<bool>(out);
}

void App::selftest_begin() {
  st_ = std::make_unique<SelfTest>();
  st_->out = *opt_.selftest;
  std::error_code ec;
  std::filesystem::create_directories(st_->out, ec);
  // The run starts from a factory-fresh board in a folder of its own, so it repeats whatever the data folder holds
  // (a saved EEPROM changes what the game does: findings.md) and never touches a player's saves.
  opt_.data /= "selftest-run";
  std::filesystem::remove_all(opt_.data, ec);
  std::filesystem::create_directories(opt_.data / "saves", ec);
  input_.virtual_pads_only();
  // A virtual gamepad presses fire, so the pad path is driven as well as the keyboard's.
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
  desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
  desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
  desc.name = "Rose Garden self-test pad";
  st_->pad_id = SDL_AttachVirtualJoystick(&desc);
  if (st_->pad_id) st_->pad = SDL_OpenJoystick(st_->pad_id);
}

void App::selftest_before_frame(uint64_t frame) {
  SelfTest &t = *st_;
  auto key = [&](uint64_t at, uint64_t hold, SDL_Scancode sc) {
    if (frame == at) push_key(window_, sc, true);
    if (frame == at + hold) push_key(window_, sc, false);
  };
  key(kCoinFrame, 6, SDL_SCANCODE_5);   // coin 1
  key(kStartFrame, 6, SDL_SCANCODE_1);  // start 1
  auto fire = [&](uint64_t at, uint64_t hold) {
    if (!t.pad) return;
    if (frame == at) SDL_SetJoystickVirtualButton(t.pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    if (frame == at + hold) SDL_SetJoystickVirtualButton(t.pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
  };
  fire(1700, 6);  // confirm the ship
  fire(1800, 6);
  fire(1900, kPlayShotFrame + 1 - 1900);  // and hold fire into the stage
  if (frame == kPlayShotFrame + 1) push_key(window_, SDL_SCANCODE_ESCAPE, true);  // Escape quits
}

void App::selftest_after_frame(uint64_t frame) {
  SelfTest &t = *st_;
  constexpr size_t kPixels = static_cast<size_t>(ibara::Machine::kScreenWidth) * ibara::Machine::kScreenHeight;

  if (frame == 1) {
    const auto &s = machine_->screen();
    t.blank_at_start = std::all_of(s.begin(), s.end(), [](uint32_t p) { return (p & 0xffffff) == 0; });
  }

  // Sound: silent until the coin (the attract sequence makes none: findings.md), then the coin's sound.
  for (const int16_t v : sound_) {
    if (frame < kCoinFrame) {
      t.loud_before_coin += v != 0;
    } else if (frame <= kSoundCheckFrame) {
      ++t.samples_after_coin;
      t.loud_after_coin += v != 0;
      t.peak_after_coin = std::max(t.peak_after_coin, std::abs(static_cast<int>(v)));
    }
  }

  if (frame == kBootShotFrame) {
    SelfTest::Step step{"boot-picture", false, "boot-picture.png", ""};
    const auto &s = machine_->screen();
    const size_t lit = static_cast<size_t>(std::count_if(s.begin(), s.end(), [](uint32_t p) {
      return (p & 0xffffff) != 0;
    }));
    const size_t colours = distinct_colours(s.data(), kPixels, 64);
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    size_t shown_colours = 0;
    if (read) {
      std::set<uint32_t> seen;
      for (int y = static_cast<int>(game_rect_.y); y < static_cast<int>(game_rect_.y + game_rect_.h); y += 3)
        for (int x = static_cast<int>(game_rect_.x); x < static_cast<int>(game_rect_.x + game_rect_.w); x += 3) {
          const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
          seen.insert((p[0] << 16) | (p[1] << 8) | p[2]);
        }
      shown_colours = seen.size();
    }
    const bool wrote = read && write_png(t.out / step.shot, rgb, w, h);
    step.ok = t.blank_at_start && lit > 1000 && colours >= 16 && shown_colours >= 16 && wrote;
    step.note = std::string(t.blank_at_start ? "blank at frame 1" : "NOT blank at frame 1") + "; frame " +
                std::to_string(frame) + " has " + std::to_string(lit) + " lit pixels in " +
                std::to_string(colours) + "+ colours, " + std::to_string(shown_colours) +
                " colours where the game is drawn on the " + std::to_string(w) + "x" + std::to_string(h) +
                " screen" + (wrote ? "" : "; the picture could not be written");
    t.steps.push_back(step);
  }

  if (frame == kSoundCheckFrame) {
    SelfTest::Step step{"sound-plays", false, "", ""};
    step.ok = audio_.ok() && !t.push_failed && t.loud_before_coin == 0 && t.loud_after_coin >= 1000 &&
              t.peak_after_coin >= 256;
    step.note = std::string(audio_.ok() ? "SDL stream open (dummy driver)" : "NO SDL audio stream") +
                (t.push_failed ? ", SDL refused samples" : "") + "; " + std::to_string(t.loud_before_coin) +
                " non-zero samples before the coin; " + std::to_string(t.loud_after_coin) + " of " +
                std::to_string(t.samples_after_coin) + " non-zero in frames 1500-1800, peak " +
                std::to_string(t.peak_after_coin);
    t.steps.push_back(step);
  }

  if (frame == kPlayShotFrame) {
    SelfTest::Step step{"coin-start-play", false, "coin-start-play.png", ""};
    // Stage 1 is Port Town: the game shows its name while the player is in the stage.
    const HudText hud = read_hud(machine_->work_ram(), "PORTTOWN");
    // Upright: the picture drawn on the screen matches the board's picture turned to stand up, and not the same
    // turned the other way.
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    float err_up = 1e9f, err_flip = 0;
    if (read) {
      constexpr int BX = 24, BY = 32;
      const auto shown = blocks(rgb, w, static_cast<int>(game_rect_.x), static_cast<int>(game_rect_.y),
                                static_cast<int>(game_rect_.w), static_cast<int>(game_rect_.h), BX, BY);
      std::vector<uint8_t> want(static_cast<size_t>(kGameWidth) * kGameHeight * 3);
      for (size_t i = 0; i < upright_.size(); ++i) {
        want[i * 3 + 0] = static_cast<uint8_t>(upright_[i] >> 16);
        want[i * 3 + 1] = static_cast<uint8_t>(upright_[i] >> 8);
        want[i * 3 + 2] = static_cast<uint8_t>(upright_[i]);
      }
      const auto expect = blocks(want, kGameWidth, 0, 0, kGameWidth, kGameHeight, BX, BY);
      std::vector<float> turned(expect.size());
      for (size_t c = 0; c < expect.size() / 3; ++c)
        for (int k = 0; k < 3; ++k) turned[c * 3 + k] = expect[(expect.size() / 3 - 1 - c) * 3 + k];
      err_up = mean_abs_diff(shown, expect);
      err_flip = mean_abs_diff(shown, turned);
    }
    const bool upright = game_rect_.h > game_rect_.w && err_up < 6.0f && err_up * 3 < err_flip;
    const bool wrote = read && write_png(t.out / step.shot, rgb, w, h);
    step.ok = t.pad && hud.found && hud.score1 > 0 && hud.credit == 0 && upright && wrote;
    char errs[96];
    std::snprintf(errs, sizeof errs, "%.1f upright vs %.1f turned over", err_up, err_flip);
    step.note = std::string(t.pad ? "" : "NO virtual pad; ") +
                (hud.found ? "the game shows stage 1's name PORTTOWN" : "PORTTOWN NOT on screen") +
                ", 1P score " + std::to_string(hud.score1) + ", credits " + std::to_string(hud.credit) +
                "; game drawn " + std::to_string(static_cast<int>(game_rect_.w)) + "x" +
                std::to_string(static_cast<int>(game_rect_.h)) + ", mean block difference " + errs +
                (wrote ? "" : "; the picture could not be written") + "; text: " + hud.around.substr(0, 56);
    t.steps.push_back(step);
  }
}

int App::selftest_finish() {
  SelfTest &t = *st_;

  // eeprom-roundtrip: what the exit just saved is what the next start reads.
  {
    SelfTest::Step step{"eeprom-roundtrip", false, "", ""};
    const std::optional<Eeprom> next_start = startup_eeprom();
    const Eeprom fresh = [] {
      Eeprom e;
      e.fill(0xffff);
      return e;
    }();
    const bool file = std::filesystem::is_regular_file(eeprom_path(opt_.data));
    const Eeprom now = machine_ ? machine_->eeprom() : fresh;
    const size_t written = static_cast<size_t>(
        std::count_if(now.begin(), now.end(), [](uint16_t v) { return v != 0xffff; }));
    step.ok = machine_ && file && t.save_error.empty() && t.saved_at_exit && next_start &&
              *next_start == *t.saved_at_exit && *next_start == now && written > 0;
    step.note = std::string(file ? "saves/eeprom.nv written at exit" : "NO saves/eeprom.nv after exit") +
                (t.save_error.empty() ? "" : " (" + t.save_error + ")") + "; " +
                (next_start ? (*next_start == now ? "read back equal to the machine's EEPROM"
                                                  : "read back DIFFERENT from the machine's EEPROM")
                            : "NOT read back") +
                "; the game wrote " + std::to_string(written) + " of 256 words";
    t.steps.push_back(step);
  }

  // bad-romset-message: the same set with one byte of u24 changed gives the message screen naming u24.
  {
    SelfTest::Step step{"bad-romset-message", false, "bad-romset-message.png", ""};
    const std::filesystem::path bad = opt_.data / "selftest-bad-set";
    std::error_code ec;
    std::filesystem::remove_all(bad, ec);
    std::filesystem::create_directories(bad, ec);
    RomSetResult good = read_rom_set(*opt_.game);
    bool made = good.problems.empty();
    for (int i = 0; i < 4 && made; ++i) {
      std::vector<uint8_t> &d = good.files.data[i];
      if (i == 3) d[0x1234] ^= 0x01;
      std::ofstream out(bad / kRomNames[i], std::ios::binary);
      out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
      made = static_cast<bool>(out);
    }
    good = RomSetResult{};
    const bool started = made && open_rom_set(bad);
    std::filesystem::remove_all(bad, ec);
    const bool names_it = screen_ == Screen::kMessage && message_.rows.size() == 1 && message_.rows[0].first == "u24";
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    size_t colours = 0;
    if (read) {
      std::set<uint32_t> seen;
      for (size_t i = 0; i + 2 < rgb.size() && seen.size() < 256; i += 3 * 7)
        seen.insert((rgb[i] << 16) | (rgb[i + 1] << 8) | rgb[i + 2]);
      colours = seen.size();
    }
    const bool wrote = read && write_png(t.out / step.shot, rgb, w, h);
    step.ok = made && !started && names_it && text_.ok() && colours >= 16 && wrote;
    step.note = std::string(made ? "" : "could not make the corrupted set; ") +
                (started ? "the corrupted set STARTED the game" : "the corrupted set was refused") + "; " +
                (names_it ? "the screen names " + message_.rows[0].first + ": " + message_.rows[0].second
                          : "the screen does NOT name u24 alone") +
                (text_.ok() ? "" : "; fonts missing") + (wrote ? "" : "; the picture could not be written");
    t.steps.push_back(step);
  }

  // bad-romset-many-problems: the worst screen a wrong set gives, Black Label's file names (two rows that wrap)
  // and two files of the wrong size, in a folder with a very long path: everything stays whole and above the keys.
  {
    SelfTest::Step step{"bad-romset-many-problems", false, "bad-romset-many-problems.png", ""};
    const std::filesystem::path other =
        opt_.data / "a-rom-set-kept-somewhere-deep-inside-a-folder-whose-name-is-much-longer-than-any-screen-"
                    "line-can-hold-so-the-path-must-be-shortened" / "ibarablk";
    std::error_code ec;
    std::filesystem::remove_all(other.parent_path(), ec);
    std::filesystem::create_directories(other, ec);
    bool made = !ec;
    for (const char *name : {"ibarablk_u4", "ibarablk_u2", "u23", "u24"}) {
      std::ofstream out(other / name, std::ios::binary);
      const std::vector<char> bytes(1000, '\x5a');
      out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      made = made && static_cast<bool>(out);
    }
    const bool started = made && open_rom_set(other);
    std::filesystem::remove_all(other.parent_path(), ec);
    const bool rows_ok = screen_ == Screen::kMessage && message_.rows.size() == 4 &&
                         message_.rows[0].first == "ibara_u4" &&
                         message_.rows[0].second.find("ibarablk_u4") != std::string::npos &&
                         message_.rows[1].first == "u2" &&
                         message_.rows[1].second.find("ibarablk_u2") != std::string::npos;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool fit = message_fit_;
    const bool read = read_canvas(rgb, w, h);
    present();
    const bool wrote = read && write_png(t.out / step.shot, rgb, w, h);
    step.ok = made && !started && rows_ok && message_.context.size() > 160 && fit && wrote;
    step.note = std::string(made ? "" : "could not make the set; ") +
                (started ? "the set STARTED the game" : "the set was refused") + " with " +
                std::to_string(message_.rows.size()) + " problems" + (rows_ok ? ", naming Black Label's files" : "") +
                "; a " + std::to_string(message_.context.size()) + "-character path; " +
                (fit ? "everything drawn whole above the keys" : "the screen does NOT fit") +
                (wrote ? "" : "; the picture could not be written");
    t.steps.push_back(step);
  }

  bool all = true;
  std::string json = "{\"steps\": [\n";
  for (size_t i = 0; i < t.steps.size(); ++i) {
    const SelfTest::Step &s = t.steps[i];
    all = all && s.ok;
    json += "  {\"name\": " + json_text(s.name) + ", \"ok\": " + (s.ok ? "true" : "false") +
            ", \"shot\": " + (s.shot.empty() ? "null" : json_text(s.shot)) + ", \"note\": " + json_text(s.note) +
            "}" + (i + 1 < t.steps.size() ? ",\n" : "\n");
  }
  json += "]}\n";
  std::ofstream out(t.out / "selftest.json", std::ios::binary);
  out << json;
  out.close();
  return all && out ? 0 : 1;
}

int App::selftest_bad_set_exit() {
  // The set given cannot be played: picture the message screen, say so, and fail.
  SelfTest &t = *st_;
  SelfTest::Step step{"rom-set", false, "rom-set-message.png", ""};
  render();
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  if (!(read_canvas(rgb, w, h) && write_png(t.out / step.shot, rgb, w, h))) step.shot.clear();
  present();
  for (const auto &[file, what] : message_.rows) step.note += file + ": " + what + "; ";
  t.steps.push_back(step);
  std::ofstream out(t.out / "selftest.json", std::ios::binary);
  out << "{\"steps\": [{\"name\": " << json_text(step.name) << ", \"ok\": false, \"shot\": "
      << (step.shot.empty() ? "null" : json_text(step.shot)) << ", \"note\": " << json_text(step.note) << "}]}\n";
  return 2;
}

}  // namespace rg
