// ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT [--game SET] [--cputrace FIRST LAST FILE]
//                [--snap FRAME FILE.png]... [--vram FRAME FILE]... [--ram FIRST LAST FILE] [--wav OUT.wav]
//                [--ram-window BASE LENGTH] [--ram-every N] [--watch FILE ADDR:LENGTH[,...]]
//                [--poke FRAME ADDR:HEX]... [--pokes FILE] [--state-out FRAME FILE]... [--state-in FILE]
//                [--cpu-timing interpreter|cache] [--engine interpreter|recomp] [--sound-trace FILE]
//                [--speed-out FILE] [--blit fast|plain] [--watch-pc FILE PC[,PC...]] [--run-ahead N]
//                [--draws FIRST LAST FILE]
// Runs the game from power-on without a window and writes one trace line per video frame (docs/spec/trace-format.md).
// --game names the game by MAME's set name (game.h: ibara, the default, ibarablk or pinkswts); DIR holds that set's
// files as MAME names them.
// --cpu-timing cache counts the CPU's time as MAME's recompiler does, with the SH7709S's cache and memory timing
// (Machine::set_cpu_timing; docs/spec/trace-format.md, "Pace"). The default, interpreter, is MAME's interpreter's.
// --engine recomp runs the CPU's instructions on the recompiler (runner/recomp/, machine_engine.h) instead of the
// interpreter, the default: the same instructions at the same cycles, so the trace is the same. Where the system gives
// no executable memory it says so and exits 2.
// --sound-trace writes a line `S <frame> <samples> <crc>` at the end of every frame: the samples the speaker got from
// power-on to the end of that frame (as --wav writes them) and the CRC-32 of those made during the frame, 16-bit
// little-endian each. It changes nothing (Machine::sound). runner/recomp/prove.py compares both engines with it.
// --speed-out FILE writes, at the end, `frames N seconds S longest_ms L at F`: the frames run, the time the machine
// took over them (run_frame alone: no trace hashing, no files), and its longest frame and which it was; then a line
// `us T1 T2 ...`, each frame's time in microseconds; with --engine recomp, then `made N ms M flushes F bytes B remade R
// deferred D` (the blocks the recompiler made, the time it took, the times it forgot them all, the memory their code
// takes at the end, the blocks made again over code written over, the times a block was left to the interpreter for
// want of time in its frame)
// and `made_us T1 T2 ...`, the time it spent making blocks in each frame.
// --blit plain draws with the blitter's plain loop (MAME's, a pixel at a time through the colour tables) instead of
// its fast path, the default (Cv1kBlitter::draw_sprite), and copies the screen as the old code did: the same video
// RAM, picture and trace, slower. For measuring the fast path against the old code (docs/notes/findings.md, "A faster
// blitter"; `runner/recomp/prove.py --blit-speed`).
// --run-ahead N (1 or 2) runs the program's run-ahead after every frame (run_ahead.h): N frames more with the buttons
// held, then back. The trace, the sound and the files are of the frames really run, so they are those of a run without
// it (`ibara check` of such a run passes as the plain one does); with --speed-out, then the lines `ahead_us T1 T2 ...`
// (the time each frame's run-ahead took: its save, its N frames and its load) and `quick saves S loads L saved_mb A
// loaded_mb B code_loads C` (what the quick state copied, Machine::quick_stats).
// --wav also writes what the sound chip gave the speaker from power-on to the end of frame N: 16,000 Hz, 16-bit
// signed, mono (docs/spec/trace-format.md, "Sound").
// --cputrace also writes every instruction executed in frames FIRST to LAST to FILE, one line each with PC, R0-R15,
// PR, SR, GBR, VBR, MACH, MACL before it runs, as `ibara cputrace` writes them up to its `|`. A debugging aid: with
// it the machine follows `ibara cputrace`'s MAME run, which does not read work RAM at the end of each frame as the
// reference trace's run does, so from the first frame that ends in the game's idle loop the trace written alongside
// no longer follows the reference (Machine::set_frame_end_ram_read).
// --snap, which may be given more than once, writes the picture drawn at the end of FRAME as a 320 x 240 PNG in the
// board's own orientation (MAME shows it turned 270 degrees). It is the picture MAME's snapshot of that frame shows
// (`ibara snap`); the trace's `fb` for a frame hashes the one before (Machine::picture).
// --vram, which may be given more than once, writes the blitter's whole video RAM at the end of FRAME: 8192 x 4096
// pens row by row, each 32 bits little-endian (bit 29 the opaque bit, then 8-bit R, G, B with the 5 bits on top). A
// research aid: the game keeps its pictures and its fonts there as textures (docs/notes/findings.md, "The menu's art"
// and "The game's lettering"). It reads the machine and changes nothing.
// --ram FIRST LAST FILE writes work RAM (8 MB, in address order) at the end of each frame FIRST to LAST, one after
// another. A research aid as --vram is (docs/notes/findings.md, "The game's frame counter"); it changes nothing.
// --ram-window BASE LENGTH (hexadecimal, BASE a work RAM address such as 0C200000) has --ram write only those LENGTH
// bytes of each frame's work RAM, and --ram-every N only every Nth frame from FIRST, so that a long stretch of frames
// stays small (docs/notes/findings.md, "Rank, medals, items and bombs").
// --watch FILE ADDR:LENGTH[,ADDR:LENGTH...] (hexadecimal work RAM pieces) writes to FILE a line `FRAME HEX HEX...`, a
// group of hex digits for each piece, at the end of every frame where any of those bytes differs from the line
// before: a cheap log of a few values over a whole credit (docs/notes/findings.md, "Achievements"). It changes nothing.
// --watch-pc FILE PC[,PC...] (hexadecimal instruction addresses) writes to FILE a line `FRAME PC PR R0 ... R15 LONG` each
// time the CPU is about to run one of those instructions, LONG the long word of work RAM the instruction's last
// register names as an address (Rn for most forms; 0 when that is not in work RAM): a research aid to find what writes
// a value, and with what (Machine::set_watch; docs/notes/findings.md, "The rank story"). It changes nothing.
// --poke FRAME ADDR:HEX, which may be given more than once, writes the bytes HEX to work RAM at ADDR (both hexadecimal)
// before FRAME is run, as nothing on the board does. A research aid for what takes the game an hour to reach
// (Machine::poke_work_ram; docs/notes/findings.md, "Gadgets for Black Label and Pink Sweets"): such a run follows no
// reference trace from there on, and no check uses it.
// --pokes FILE gives many: one `<frame> <ADDR>:<HEX>` a line, as --poke takes them (blank lines and lines starting `#`
// are skipped); the pokes of one frame are written in the order the file and the command line give them. The whole
// games' lists (runner/whole_game/README.md) are played with it, and MAME is given the same writes at the same frame
// boundary, so such a run is compared with MAME's.
// --state-out FRAME FILE, which may be given more than once, writes the whole machine at the end of FRAME
// (Machine::save_state); --state-in FILE starts from one of them instead of from power-on, at the frame after it, with
// the inputs and pokes from there on. A research aid for what comes late in a credit (docs/notes/findings.md,
// "Achievements for Black Label and Pink Sweets"): the trace holds only the frames run, so no check uses it. A file is
// for the build of the runner and the game that wrote it.
// --draws FIRST LAST FILE writes, for each frame FIRST to LAST, the blitter's draws run in that frame
// (Machine::set_draw_log): a head of four little-endian fields, the frame (u32), the scroll registers at its end (u16
// x, u16 y) and the count (u32), then that many Cv1kBlitter::DrawRecord as they lie in memory (28 bytes each,
// little-endian). A research aid (docs/notes/findings.md, "Enemy bullets"); it changes nothing.
// Exit 0 when frame N is written, 2 for a bad command line or ROM set, 1 if a trace, picture or sound file cannot be
// written.
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game.h"
#include "crc32.h"
#include "machine.h"
#include "machine_engine.h"
#include "png.h"
#include "power_on_clock.h"
#include "roms.h"
#include "run_ahead.h"
#include "state.h"
#include "trace.h"
#include "wav.h"
#include "ymz770.h"

namespace {

constexpr const char *kUsage =
    "usage: ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT [--game SET] "
    "[--cputrace FIRST LAST FILE] [--snap FRAME FILE.png]... [--vram FRAME FILE]... [--ram FIRST LAST FILE] "
    "[--wav OUT.wav] [--ram-window BASE LENGTH] [--ram-every N] [--watch FILE ADDR:LENGTH[,...]] "
    "[--poke FRAME ADDR:HEX]... [--pokes FILE] [--state-out FRAME FILE]... [--state-in FILE] "
    "[--cpu-timing interpreter|cache] [--engine interpreter|recomp] [--sound-trace FILE] [--speed-out FILE] "
    "[--blit fast|plain] [--watch-pc FILE PC[,PC...]] [--run-ahead N] [--draws FIRST LAST FILE]";

struct Options {
  std::filesystem::path rom_dir, inputs, trace;
  uint64_t frames = 0;
  uint64_t cpu_first = 0, cpu_last = 0;  // 0: no instruction trace
  std::filesystem::path cpu_trace;
  std::multimap<uint64_t, std::filesystem::path> snaps;  // frame -> PNG file
  std::multimap<uint64_t, std::filesystem::path> vrams;  // frame -> raw video RAM file
  uint64_t ram_first = 0, ram_last = 0;  // 0: no work RAM written
  std::filesystem::path ram_file;
  uint32_t ram_base = 0, ram_length = 0;                // --ram-window: 0 length for the whole of work RAM
  uint64_t ram_every = 1;                                // --ram-every
  std::filesystem::path watch_file;                      // --watch: empty for none
  std::vector<std::pair<uint32_t, uint32_t>> watch;      // its pieces of work RAM: address, length
  std::filesystem::path watch_pc_file;                   // --watch-pc: empty for none
  std::vector<uint32_t> watch_pcs;                       // its instructions
  std::multimap<uint64_t, std::pair<uint32_t, std::vector<uint8_t>>> pokes;  // --poke: frame -> address, bytes
  std::multimap<uint64_t, std::filesystem::path> states;  // --state-out: frame -> file
  std::filesystem::path state_in;                        // --state-in: empty for power-on
  std::filesystem::path wav;                             // empty: no sound file
  std::filesystem::path sound_trace;                     // --sound-trace: empty for none
  std::filesystem::path speed_out;                       // --speed-out: empty for none
  uint64_t draws_first = 0, draws_last = 0;              // --draws: 0 for none
  std::filesystem::path draws_file;
  bool recomp = false;                                   // --engine recomp
  bool plain_blit = false;                               // --blit plain
  int run_ahead = 0;                                     // --run-ahead: 0 for none
  ibara::Machine::CpuTiming cpu_timing = ibara::Machine::CpuTiming::interpreter;
  const ibara::Game *game = &ibara::game_ibara();
};

struct InputEvent {
  uint64_t frame;
  ibara::Button button;
  bool down;
};

// The --cputrace file, written in binary with a large buffer.
struct CpuTraceFile {
  std::FILE *file = nullptr;
  bool open(const std::filesystem::path &path) {
#ifdef _WIN32
    if (_wfopen_s(&file, path.c_str(), L"wb") != 0) file = nullptr;
#else
    file = std::fopen(path.c_str(), "wb");
#endif
    if (file) std::setvbuf(file, nullptr, _IOFBF, 1 << 20);
    return file != nullptr;
  }
  bool close() {
    if (!file) return true;
    const bool ok = std::fclose(file) == 0;
    file = nullptr;
    return ok;
  }
  ~CpuTraceFile() { close(); }
};

int fail(int code, const std::string &message) {
  std::fprintf(stderr, "ibara-headless: %s\n", message.c_str());
  return code;
}

std::optional<uint64_t> parse_count(std::string_view s) {
  uint64_t v = 0;
  auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || end != s.data() + s.size() || v == 0) return std::nullopt;
  return v;
}

using Pokes = std::multimap<uint64_t, std::pair<uint32_t, std::vector<uint8_t>>>;

// One poke, as --poke and a --pokes line give it: a frame number and `ADDR:HEX`, a work RAM address and its new bytes
// in hexadecimal. False, adding nothing, for anything else.
bool add_poke(std::string_view frame_text, std::string_view one, Pokes &pokes) {
  const auto frame = parse_count(frame_text);
  const size_t colon = one.find(':');
  const std::string_view digits = colon == std::string_view::npos ? std::string_view() : one.substr(colon + 1);
  auto hex = [](std::string_view v, uint32_t &x) {
    auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), x, 16);
    return !v.empty() && ec == std::errc() && end == v.data() + v.size();
  };
  uint32_t base = 0;
  std::vector<uint8_t> bytes;
  const uint32_t ram_end = ibara::Machine::kWorkRamBase + static_cast<uint32_t>(ibara::Machine::kWorkRamSize);
  bool ok = frame && !digits.empty() && digits.size() % 2 == 0 && hex(one.substr(0, colon), base) &&
            base >= ibara::Machine::kWorkRamBase && base < ram_end && digits.size() / 2 <= ram_end - base;
  for (size_t k = 0; ok && k < digits.size(); k += 2) {
    uint32_t b = 0;
    ok = hex(digits.substr(k, 2), b);
    bytes.push_back(static_cast<uint8_t>(b));
  }
  if (ok) pokes.emplace(*frame, std::make_pair(base, std::move(bytes)));
  return ok;
}

// Returns an error message, or an empty string with `out` filled.
std::string parse_options(int argc, char **argv, Options &out) {
  std::map<std::string, std::string> given;
  for (int i = 1; i < argc; ++i) {
    const std::string name = argv[i];
    if (name == "--cputrace") {
      if (out.cpu_first != 0) return "option --cputrace given twice";
      if (i + 3 >= argc) return "option --cputrace needs FIRST LAST FILE";
      const auto first = parse_count(argv[i + 1]);
      const auto last = parse_count(argv[i + 2]);
      if (!first || !last || *last < *first)
        return "--cputrace takes two frame numbers, FIRST <= LAST, then a file";
      out.cpu_first = *first;
      out.cpu_last = *last;
      out.cpu_trace = std::filesystem::path(argv[i + 3]);
      i += 3;
      continue;
    }
    if (name == "--snap") {
      if (i + 2 >= argc) return "option --snap needs FRAME FILE.png";
      const auto frame = parse_count(argv[i + 1]);
      if (!frame) return std::string("--snap takes a frame number, not `") + argv[i + 1] + "`";
      out.snaps.emplace(*frame, std::filesystem::path(argv[i + 2]));
      i += 2;
      continue;
    }
    if (name == "--ram") {
      if (out.ram_first != 0) return "option --ram given twice";
      if (i + 3 >= argc) return "option --ram needs FIRST LAST FILE";
      const auto first = parse_count(argv[i + 1]);
      const auto last = parse_count(argv[i + 2]);
      if (!first || !last || *last < *first) return "--ram takes two frame numbers, FIRST <= LAST, then a file";
      out.ram_first = *first;
      out.ram_last = *last;
      out.ram_file = std::filesystem::path(argv[i + 3]);
      i += 3;
      continue;
    }
    if (name == "--draws") {
      if (out.draws_first != 0) return "option --draws given twice";
      if (i + 3 >= argc) return "option --draws needs FIRST LAST FILE";
      const auto first = parse_count(argv[i + 1]);
      const auto last = parse_count(argv[i + 2]);
      if (!first || !last || *last < *first) return "--draws takes two frame numbers, FIRST <= LAST, then a file";
      out.draws_first = *first;
      out.draws_last = *last;
      out.draws_file = std::filesystem::path(argv[i + 3]);
      i += 3;
      continue;
    }
    if (name == "--ram-every") {
      if (i + 1 >= argc) return "option --ram-every needs N";
      const auto every = parse_count(argv[i + 1]);
      if (!every) return std::string("--ram-every takes a positive whole number, not `") + argv[i + 1] + "`";
      out.ram_every = *every;
      i += 1;
      continue;
    }
    if (name == "--ram-window") {
      if (i + 2 >= argc) return "option --ram-window needs BASE LENGTH";
      auto hex = [](std::string_view v, uint32_t &x) {
        auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), x, 16);
        return ec == std::errc() && end == v.data() + v.size();
      };
      const uint32_t ram_end = ibara::Machine::kWorkRamBase + static_cast<uint32_t>(ibara::Machine::kWorkRamSize);
      if (!hex(argv[i + 1], out.ram_base) || !hex(argv[i + 2], out.ram_length) || out.ram_length == 0 ||
          out.ram_base < ibara::Machine::kWorkRamBase || out.ram_base >= ram_end ||
          out.ram_length > ram_end - out.ram_base)
        return "--ram-window takes a work RAM address and a length inside work RAM, both hexadecimal";
      i += 2;
      continue;
    }
    if (name == "--watch") {
      if (!out.watch_file.empty()) return "option --watch given twice";
      if (i + 2 >= argc) return "option --watch needs FILE ADDR:LENGTH[,ADDR:LENGTH...]";
      out.watch_file = std::filesystem::path(argv[i + 1]);
      std::string_view spec = argv[i + 2];
      const uint32_t ram_end = ibara::Machine::kWorkRamBase + static_cast<uint32_t>(ibara::Machine::kWorkRamSize);
      while (!spec.empty()) {
        const size_t comma = spec.find(',');
        const std::string_view one = spec.substr(0, comma);
        spec = comma == std::string_view::npos ? std::string_view() : spec.substr(comma + 1);
        const size_t colon = one.find(':');
        uint32_t base = 0, length = 0;
        auto hex = [](std::string_view v, uint32_t &x) {
          auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), x, 16);
          return ec == std::errc() && end == v.data() + v.size();
        };
        if (colon == std::string_view::npos || !hex(one.substr(0, colon), base) || !hex(one.substr(colon + 1), length) ||
            length == 0 || base < ibara::Machine::kWorkRamBase || base >= ram_end || length > ram_end - base)
          return "--watch takes work RAM pieces as ADDR:LENGTH, both hexadecimal, comma-separated";
        out.watch.emplace_back(base, length);
      }
      i += 2;
      continue;
    }
    if (name == "--watch-pc") {
      if (!out.watch_pc_file.empty()) return "option --watch-pc given twice";
      if (i + 2 >= argc) return "option --watch-pc needs FILE PC[,PC...]";
      out.watch_pc_file = std::filesystem::path(argv[i + 1]);
      std::string_view spec = argv[i + 2];
      while (!spec.empty()) {
        const size_t comma = spec.find(',');
        const std::string_view one = spec.substr(0, comma);
        spec = comma == std::string_view::npos ? std::string_view() : spec.substr(comma + 1);
        uint32_t pc = 0;
        auto [end, ec] = std::from_chars(one.data(), one.data() + one.size(), pc, 16);
        if (ec != std::errc() || end != one.data() + one.size() || (pc & 1))
          return "--watch-pc takes instruction addresses, hexadecimal and even, comma-separated";
        out.watch_pcs.push_back(pc);
      }
      i += 2;
      continue;
    }
    if (name == "--poke") {
      if (i + 2 >= argc) return "option --poke needs FRAME ADDR:HEX";
      if (!add_poke(argv[i + 1], argv[i + 2], out.pokes))
        return "--poke takes a frame number and ADDR:HEX, a work RAM address and its new bytes in hexadecimal";
      i += 2;
      continue;
    }
    if (name == "--pokes") {
      if (i + 1 >= argc) return "option --pokes needs FILE";
      std::ifstream in{std::filesystem::path(argv[i + 1])};
      if (!in) return std::string("cannot open the pokes file ") + argv[i + 1];
      std::string line;
      for (int n = 1; std::getline(in, line); ++n) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find_first_not_of(" \t") == std::string::npos || line[line.find_first_not_of(" \t")] == '#')
          continue;
        std::istringstream fields(line);
        std::string frame, spec, extra;
        fields >> frame >> spec;
        if (fields >> extra || !add_poke(frame, spec, out.pokes))
          return "pokes line " + std::to_string(n) + " is not `<frame> <ADDR>:<HEX>`: " + line;
      }
      i += 1;
      continue;
    }
    if (name == "--state-out") {
      if (i + 2 >= argc) return "option --state-out needs FRAME FILE";
      const auto frame = parse_count(argv[i + 1]);
      if (!frame) return std::string("--state-out takes a frame number, not `") + argv[i + 1] + "`";
      out.states.emplace(*frame, std::filesystem::path(argv[i + 2]));
      i += 2;
      continue;
    }
    if (name == "--vram") {
      if (i + 2 >= argc) return "option --vram needs FRAME FILE";
      const auto frame = parse_count(argv[i + 1]);
      if (!frame) return std::string("--vram takes a frame number, not `") + argv[i + 1] + "`";
      out.vrams.emplace(*frame, std::filesystem::path(argv[i + 2]));
      i += 2;
      continue;
    }
    if (name != "--rom-dir" && name != "--inputs" && name != "--frames" && name != "--trace" && name != "--wav" &&
        name != "--cpu-timing" && name != "--game" && name != "--state-in" && name != "--engine" &&
        name != "--sound-trace" && name != "--speed-out" && name != "--blit" && name != "--run-ahead")
      return "unknown option `" + name + "`; " + kUsage;
    if (given.count(name)) return "option " + name + " given twice";
    if (i + 1 >= argc) return "option " + name + " needs a value";
    given[name] = argv[++i];
  }
  for (const char *name : {"--rom-dir", "--inputs", "--frames", "--trace"})
    if (!given.count(name)) return std::string("missing option ") + name + "; " + kUsage;
  const auto frames = parse_count(given["--frames"]);
  if (!frames) return "--frames takes a positive whole number, not `" + given["--frames"] + "`";
  out.frames = *frames;
  if (!out.snaps.empty() && out.snaps.rbegin()->first > out.frames)
    return "--snap asks for frame " + std::to_string(out.snaps.rbegin()->first) + ", past --frames";
  if (out.ram_last > out.frames) return "--ram asks for frame " + std::to_string(out.ram_last) + ", past --frames";
  if (out.draws_last > out.frames)
    return "--draws asks for frame " + std::to_string(out.draws_last) + ", past --frames";
  if (!out.vrams.empty() && out.vrams.rbegin()->first > out.frames)
    return "--vram asks for frame " + std::to_string(out.vrams.rbegin()->first) + ", past --frames";
  if (!out.states.empty() && out.states.rbegin()->first > out.frames)
    return "--state-out asks for frame " + std::to_string(out.states.rbegin()->first) + ", past --frames";
  if (given.count("--state-in")) out.state_in = std::filesystem::path(given["--state-in"]);
  out.rom_dir = std::filesystem::path(given["--rom-dir"]);
  out.inputs = std::filesystem::path(given["--inputs"]);
  if (given.count("--wav")) out.wav = std::filesystem::path(given["--wav"]);
  if (given.count("--cpu-timing")) {
    const std::string &t = given["--cpu-timing"];
    if (t == "cache")
      out.cpu_timing = ibara::Machine::CpuTiming::cache;
    else if (t != "interpreter")
      return "--cpu-timing takes `interpreter` or `cache`, not `" + t + "`";
  }
  if (given.count("--engine")) {
    const std::string &e = given["--engine"];
    if (e == "recomp")
      out.recomp = true;
    else if (e != "interpreter")
      return "--engine takes `interpreter` or `recomp`, not `" + e + "`";
  }
  if (given.count("--speed-out")) out.speed_out = std::filesystem::path(given["--speed-out"]);
  if (given.count("--blit")) {
    if (given["--blit"] != "fast" && given["--blit"] != "plain")
      return "--blit takes `fast` or `plain`, not `" + given["--blit"] + "`";
    out.plain_blit = given["--blit"] == "plain";
  }
  if (given.count("--run-ahead")) {
    const auto n = parse_count(given["--run-ahead"]);
    if (!n || *n > static_cast<uint64_t>(ibara::RunAhead::kMaxFrames))
      return "--run-ahead takes 1 or 2, not `" + given["--run-ahead"] + "`";
    out.run_ahead = static_cast<int>(*n);
  }
  if (given.count("--sound-trace")) out.sound_trace = std::filesystem::path(given["--sound-trace"]);
  if (given.count("--game")) {
    const std::string &g = given["--game"];
    out.game = ibara::find_game(g);
    if (!out.game) {
      std::string known;
      for (const ibara::Game &k : ibara::games()) known += (known.empty() ? "`" : ", `") + std::string(k.id) + "`";
      return "--game takes one of " + known + ", not `" + g + "`";
    }
  }
  out.trace = std::filesystem::path(given["--trace"]);
  return {};
}

// One `<frame> <button> <0|1>` per line, sorted by frame. Returns an error message, or an empty string.
std::string read_inputs(const std::filesystem::path &path, std::vector<InputEvent> &out) {
  std::ifstream in(path);
  if (!in) return "cannot open the inputs file " + path.string();
  std::string line;
  for (int n = 1; std::getline(in, line); ++n) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t") == std::string::npos) continue;
    std::istringstream fields(line);
    std::string frame, button, value, extra;
    fields >> frame >> button >> value;
    const auto f = parse_count(frame);
    const auto b = ibara::button_from_name(button);
    if (!f || !b || (value != "0" && value != "1") || (fields >> extra))
      return "inputs line " + std::to_string(n) + " is not `<frame> <button> <0|1>`: " + line;
    if (!out.empty() && *f < out.back().frame) return "inputs line " + std::to_string(n) + " is out of frame order";
    out.push_back({*f, *b, value == "1"});
  }
  return {};
}

// --blit plain: the blitter's draws and screen copy take the plain path (Cv1kBlitter::Watcher::plain); nothing else
// is watched.
class PlainBlit : public ibara::Cv1kBlitter::Watcher {
 public:
  void begin(ibara::Cv1kBlitter::Part, const ibara::Cv1kBlitter::DrawOp *) override {}
  void end(ibara::Cv1kBlitter::Part) override {}
  bool plain() const override { return true; }
};

int run(int argc, char **argv) {
  Options opt;
  if (std::string e = parse_options(argc, argv, opt); !e.empty()) return fail(2, e);
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) return fail(2, e);
  std::vector<InputEvent> events;
  if (std::string e = read_inputs(opt.inputs, events); !e.empty()) return fail(2, e);

  ibara::Roms roms;
  try {
    roms = ibara::Roms::load(opt.rom_dir, *opt.game);
  } catch (const ibara::RomError &e) {
    return fail(2, e.what());
  }
  ibara::Machine machine(std::move(roms), clock);
  // `ibara cputrace`'s MAME run reads no memory at the end of a frame, unlike the reference trace's.
  machine.set_frame_end_ram_read(opt.cpu_first == 0);
  machine.set_sound_recording(!opt.wav.empty() || !opt.sound_trace.empty());
  machine.set_cpu_timing(opt.cpu_timing);
  PlainBlit plain_blit;
  if (opt.plain_blit) machine.set_blit_watcher(&plain_blit);
  if (opt.recomp && !ibara::recomp::use_recompiler(machine))
    return fail(2, "--engine recomp: this system gives the recompiler no executable memory");
  if (!opt.state_in.empty()) {
    std::ifstream in(opt.state_in, std::ios::binary);
    if (!in) return fail(2, "cannot open the state " + opt.state_in.string());
    const std::vector<uint8_t> state((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    try {
      machine.load_state(state);
    } catch (const ibara::StateError &e) {
      return fail(2, opt.state_in.string() + ": " + e.what());
    }
    if (machine.frame() >= opt.frames)
      return fail(2, "the state is of frame " + std::to_string(machine.frame()) + ", not before --frames");
  }

  ibara::TraceWriter trace(opt.trace);
  if (!trace.ok()) return fail(1, "cannot write the trace " + opt.trace.string());
  CpuTraceFile cpu_trace;
  if (opt.cpu_first != 0 && !cpu_trace.open(opt.cpu_trace))
    return fail(1, "cannot write the instruction trace " + opt.cpu_trace.string());
  std::ofstream ram_out;
  if (opt.ram_first != 0) {
    ram_out.open(opt.ram_file, std::ios::binary | std::ios::trunc);
    if (!ram_out) return fail(1, "cannot write the work RAM " + opt.ram_file.string());
  }
  std::ofstream sound_out;
  if (!opt.sound_trace.empty()) {
    sound_out.open(opt.sound_trace, std::ios::binary | std::ios::trunc);
    if (!sound_out) return fail(1, "cannot write the sound trace " + opt.sound_trace.string());
  }
  size_t sound_hashed = 0;  // samples before the frame's
  std::ofstream watch_out;
  std::string watch_last;
  if (!opt.watch_file.empty()) {
    watch_out.open(opt.watch_file, std::ios::binary | std::ios::trunc);
    if (!watch_out) return fail(1, "cannot write the watched RAM " + opt.watch_file.string());
  }
  std::ofstream watch_pc_out;
  if (!opt.watch_pc_file.empty()) {
    watch_pc_out.open(opt.watch_pc_file, std::ios::binary | std::ios::trunc);
    if (!watch_pc_out) return fail(1, "cannot write the watched instructions " + opt.watch_pc_file.string());
    machine.set_watch(opt.watch_pcs, [&machine, &watch_pc_out](const ibara::Sh3 &cpu, uint32_t pc) {
      const std::vector<uint8_t> &ram = machine.work_ram();
      const uint32_t off = (pc & 0x1fffffff) - ibara::Machine::kWorkRamBase;
      const uint16_t op = off + 1 < ram.size() ? static_cast<uint16_t>(ram[off] << 8 | ram[off + 1]) : 0;
      const uint32_t at = (cpu.r((op >> 8) & 15) & 0x1fffffff) - ibara::Machine::kWorkRamBase;
      const uint32_t value = at + 3 < ram.size() ? static_cast<uint32_t>(ram[at] << 24 | ram[at + 1] << 16 |
                                                                          ram[at + 2] << 8 | ram[at + 3])
                                                 : 0;
      char line[256];
      int n = std::snprintf(line, sizeof line, "%llu %08x %08x", static_cast<unsigned long long>(machine.frame()),
                            pc, cpu.pr());
      for (int k = 0; k < 16; ++k) n += std::snprintf(line + n, sizeof line - static_cast<size_t>(n), " %08x", cpu.r(k));
      std::snprintf(line + n, sizeof line - static_cast<size_t>(n), " %08x\n", value);
      watch_pc_out << line;
    });
  }
  std::ofstream draws_out;
  std::vector<ibara::Cv1kBlitter::DrawRecord> draws;
  if (opt.draws_first != 0) {
    draws_out.open(opt.draws_file, std::ios::binary | std::ios::trunc);
    if (!draws_out) return fail(1, "cannot write the draws " + opt.draws_file.string());
  }
  long long machine_ns = 0, longest_ns = 0;
  uint64_t frames_run = 0, longest_at = 0;
  std::vector<long long> frame_us, made_us, ahead_us;
  ibara::RunAhead ahead;
  size_t next = 0;
  while (next < events.size() && events[next].frame <= machine.frame()) ++next;  // before the state it starts from
  for (uint64_t frame = machine.frame() + 1; frame <= opt.frames; ++frame) {
    for (; next < events.size() && events[next].frame == frame; ++next)
      machine.set_button(events[next].button, events[next].down);
    const auto [pfirst, plast] = opt.pokes.equal_range(frame);
    for (auto it = pfirst; it != plast; ++it)
      for (size_t k = 0; k < it->second.second.size(); ++k)
        machine.poke_work_ram(it->second.first + static_cast<uint32_t>(k), it->second.second[k]);
    if (frame == opt.cpu_first) machine.set_cpu_trace(cpu_trace.file);
    draws.clear();
    machine.set_draw_log(frame >= opt.draws_first && frame <= opt.draws_last ? &draws : nullptr);
    const auto frame_start = std::chrono::steady_clock::now();
    const uint64_t made_before = machine.cpu_engine() ? machine.cpu_engine()->stats().make_ns : 0;
    machine.run_frame();
    const auto frame_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() -
                                                                               frame_start).count();
    machine_ns += frame_ns;
    if (!opt.speed_out.empty()) frame_us.push_back(frame_ns / 1000);
    if (!opt.speed_out.empty() && machine.cpu_engine())
      made_us.push_back(static_cast<long long>((machine.cpu_engine()->stats().make_ns - made_before) / 1000));
    ++frames_run;
    if (frame_ns > longest_ns) {
      longest_ns = frame_ns;
      longest_at = frame;
    }
    if (frame == opt.cpu_last) machine.set_cpu_trace(nullptr);
    if (opt.draws_first != 0 && frame >= opt.draws_first && frame <= opt.draws_last) {
      static_assert(sizeof(ibara::Cv1kBlitter::DrawRecord) == 28);
      const uint32_t head[3] = {static_cast<uint32_t>(frame),
                                (machine.scroll_x() & 0xffffu) | ((machine.scroll_y() & 0xffffu) << 16),
                                static_cast<uint32_t>(draws.size())};
      draws_out.write(reinterpret_cast<const char *>(head), sizeof head);
      draws_out.write(reinterpret_cast<const char *>(draws.data()),
                      static_cast<std::streamsize>(draws.size() * sizeof draws[0]));
      if (!draws_out) return fail(1, "cannot write the draws " + opt.draws_file.string());
    }
    trace.frame(machine.frame(), machine.ram_crc(), machine.picture_crc());
    if (sound_out.is_open()) {
      const std::vector<int16_t> &samples = machine.sound();
      std::vector<uint8_t> bytes;
      bytes.reserve((samples.size() - sound_hashed) * 2);
      for (size_t k = sound_hashed; k < samples.size(); ++k) {
        bytes.push_back(static_cast<uint8_t>(samples[k]));
        bytes.push_back(static_cast<uint8_t>(static_cast<uint16_t>(samples[k]) >> 8));
      }
      sound_hashed = samples.size();
      char line[64];
      std::snprintf(line, sizeof line, "S %llu %zu %08x\n", static_cast<unsigned long long>(machine.frame()),
                    samples.size(), ibara::crc32(0, bytes.data(), bytes.size()));
      sound_out << line;
      if (!sound_out) return fail(1, "cannot write the sound trace " + opt.sound_trace.string());
    }
    if (opt.ram_first != 0 && frame >= opt.ram_first && frame <= opt.ram_last &&
        (frame - opt.ram_first) % opt.ram_every == 0) {
      const std::vector<uint8_t> &ram = machine.work_ram();
      const size_t at = opt.ram_length ? opt.ram_base - ibara::Machine::kWorkRamBase : 0;
      const size_t length = opt.ram_length ? opt.ram_length : ram.size();
      ram_out.write(reinterpret_cast<const char *>(ram.data() + at), static_cast<std::streamsize>(length));
      if (!ram_out) return fail(1, "cannot write the work RAM " + opt.ram_file.string());
    }
    if (!opt.watch.empty()) {
      // One line, `<frame> <hex> <hex>...` (a piece each), whenever any watched byte differs from the line before.
      static const char digits[] = "0123456789abcdef";
      const std::vector<uint8_t> &ram = machine.work_ram();
      std::string now;
      for (const auto &[base, length] : opt.watch) {
        now += ' ';
        for (uint32_t k = 0; k < length; ++k) {
          const uint8_t b = ram[base - ibara::Machine::kWorkRamBase + k];
          now += digits[b >> 4];
          now += digits[b & 15];
        }
      }
      if (now != watch_last) {
        watch_out << frame << now << '\n';
        if (!watch_out) return fail(1, "cannot write the watched RAM " + opt.watch_file.string());
        watch_last = std::move(now);
      }
    }
    const auto [first, last] = opt.snaps.equal_range(frame);
    for (auto it = first; it != last; ++it)
      if (!ibara::write_png(it->second, machine.screen(), ibara::Machine::kScreenWidth,
                            ibara::Machine::kScreenHeight))
        return fail(1, "cannot write the picture " + it->second.string());
    const auto [sfirst, slast] = opt.states.equal_range(frame);
    for (auto it = sfirst; it != slast; ++it) {
      const std::vector<uint8_t> state = machine.save_state();
      std::ofstream out(it->second, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char *>(state.data()), static_cast<std::streamsize>(state.size()));
      if (!out) return fail(1, "cannot write the state " + it->second.string());
    }
    const auto [vfirst, vlast] = opt.vrams.equal_range(frame);
    for (auto it = vfirst; it != vlast; ++it) {
      const std::vector<uint32_t> &vram = machine.video_ram();
      std::ofstream out(it->second, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char *>(vram.data()), static_cast<std::streamsize>(vram.size() * 4));
      if (!out) return fail(1, "cannot write the video RAM " + it->second.string());
    }
    if (opt.run_ahead > 0) {
      if (!ahead.run(machine, opt.run_ahead)) return fail(1, "no memory for the run-ahead's quick state");
      if (!opt.speed_out.empty()) ahead_us.push_back(static_cast<long long>(ahead.last().total_ns / 1000));
    }
  }
  machine.set_cpu_trace(nullptr);
  if (!trace.finish()) return fail(1, "writing the trace " + opt.trace.string() + " failed");
  if (opt.cpu_first != 0 && (machine.cpu_trace_failed() || !cpu_trace.close()))
    return fail(1, "writing the instruction trace " + opt.cpu_trace.string() + " failed");
  if (!opt.speed_out.empty()) {
    std::ofstream out(opt.speed_out, std::ios::binary | std::ios::trunc);
    out << "frames " << frames_run << " seconds " << static_cast<double>(machine_ns) / 1e9 << " longest_ms "
        << static_cast<double>(longest_ns) / 1e6 << " at " << longest_at << "\nus";
    for (const long long t : frame_us) out << ' ' << t;
    out << '\n';
    if (const ibara::CpuEngine *e = machine.cpu_engine()) {
      const ibara::CpuEngine::Stats st = e->stats();
      out << "made " << st.blocks << " ms " << static_cast<double>(st.make_ns) / 1e6 << " flushes " << st.flushes
          << " bytes " << st.code_bytes << " remade " << st.remade << " deferred " << st.deferred << "\nmade_us";
      for (const long long t : made_us) out << ' ' << t;
      out << '\n';
    }
    if (opt.run_ahead > 0) {
      out << "ahead_us";
      for (const long long t : ahead_us) out << ' ' << t;
      const ibara::Machine::QuickStats q = machine.quick_stats();
      out << "\nquick saves " << q.saves << " loads " << q.loads << " saved_mb "
          << static_cast<double>(q.saved_bytes) / 1048576.0 << " loaded_mb "
          << static_cast<double>(q.loaded_bytes) / 1048576.0 << " code_loads " << q.code_loads << '\n';
    }
    if (!out) return fail(1, "cannot write " + opt.speed_out.string());
  }
  if (!opt.wav.empty() && !ibara::write_wav(opt.wav, machine.sound(), ibara::Ymz770::kSampleRate))
    return fail(1, "cannot write the sound " + opt.wav.string());
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception &e) {
    return fail(1, e.what());
  }
}
