// ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT [--cputrace FIRST LAST FILE]
//                [--snap FRAME FILE.png]... [--wav OUT.wav]
// Runs the game from power-on without a window and writes one trace line per video frame (docs/spec/trace-format.md).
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
// Exit 0 when frame N is written, 2 for a bad command line or ROM set, 1 if a trace, picture or sound file cannot be
// written.
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "machine.h"
#include "png.h"
#include "roms.h"
#include "trace.h"
#include "wav.h"
#include "ymz770.h"

namespace {

constexpr const char *kUsage =
    "usage: ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT [--cputrace FIRST LAST FILE] "
    "[--snap FRAME FILE.png]... [--wav OUT.wav]";

struct Options {
  std::filesystem::path rom_dir, inputs, trace;
  uint64_t frames = 0;
  uint64_t cpu_first = 0, cpu_last = 0;  // 0: no instruction trace
  std::filesystem::path cpu_trace;
  std::multimap<uint64_t, std::filesystem::path> snaps;  // frame -> PNG file
  std::filesystem::path wav;                             // empty: no sound file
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
    if (name != "--rom-dir" && name != "--inputs" && name != "--frames" && name != "--trace" && name != "--wav")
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
  out.rom_dir = std::filesystem::path(given["--rom-dir"]);
  out.inputs = std::filesystem::path(given["--inputs"]);
  if (given.count("--wav")) out.wav = std::filesystem::path(given["--wav"]);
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

// The time the clock chip holds at power-on: IBARA_CLOCK (`YYYY-MM-DDTHH:MM:SS`, local time), else the PC's local
// time, as MAME gives the chip the machine's base time (docs/spec/trace-format.md). Returns an error message, or an
// empty string with `out` filled.
std::string power_on_time(ibara::RtcTime &out) {
  using namespace std::chrono;
  char *text = nullptr;
  size_t length = 0;
#ifdef _WIN32
  if (_dupenv_s(&text, &length, "IBARA_CLOCK") != 0) text = nullptr;
  const std::string value = text ? text : "";
  std::free(text);
#else
  const char *env = std::getenv("IBARA_CLOCK");
  const std::string value = env ? env : "";
  (void)length;
#endif
  if (value.empty()) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    out = {local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_wday + 1,
           local.tm_hour, local.tm_min, local.tm_sec};
    return {};
  }
  int y = 0;
  unsigned mo = 0, d = 0, h = 0, mi = 0, s = 0;
  char tail = 0;
  if (std::sscanf(value.c_str(), "%4d-%2u-%2uT%2u:%2u:%2u%c", &y, &mo, &d, &h, &mi, &s, &tail) != 6 ||
      value.size() != 19)
    return "IBARA_CLOCK is not YYYY-MM-DDTHH:MM:SS: " + value;
  const year_month_day date{year{y}, month{mo}, day{d}};
  if (!date.ok() || h > 23 || mi > 59 || s > 59) return "IBARA_CLOCK is not a valid time: " + value;
  // MAME's day of week counts from 1 for Sunday (system_time weekday + 1).
  const unsigned weekday_from_sunday = weekday{sys_days{date}}.c_encoding();
  out = {y, static_cast<int>(mo), static_cast<int>(d), static_cast<int>(weekday_from_sunday) + 1,
         static_cast<int>(h), static_cast<int>(mi), static_cast<int>(s)};
  return {};
}

int run(int argc, char **argv) {
  Options opt;
  if (std::string e = parse_options(argc, argv, opt); !e.empty()) return fail(2, e);
  ibara::RtcTime clock;
  if (std::string e = power_on_time(clock); !e.empty()) return fail(2, e);
  std::vector<InputEvent> events;
  if (std::string e = read_inputs(opt.inputs, events); !e.empty()) return fail(2, e);

  ibara::Roms roms;
  try {
    roms = ibara::Roms::load(opt.rom_dir);
  } catch (const ibara::RomError &e) {
    return fail(2, e.what());
  }
  ibara::Machine machine(std::move(roms), clock);
  // `ibara cputrace`'s MAME run reads no memory at the end of a frame, unlike the reference trace's.
  machine.set_frame_end_ram_read(opt.cpu_first == 0);
  machine.set_sound_recording(!opt.wav.empty());

  ibara::TraceWriter trace(opt.trace);
  if (!trace.ok()) return fail(1, "cannot write the trace " + opt.trace.string());
  CpuTraceFile cpu_trace;
  if (opt.cpu_first != 0 && !cpu_trace.open(opt.cpu_trace))
    return fail(1, "cannot write the instruction trace " + opt.cpu_trace.string());
  size_t next = 0;
  for (uint64_t frame = 1; frame <= opt.frames; ++frame) {
    for (; next < events.size() && events[next].frame == frame; ++next)
      machine.set_button(events[next].button, events[next].down);
    if (frame == opt.cpu_first) machine.set_cpu_trace(cpu_trace.file);
    machine.run_frame();
    if (frame == opt.cpu_last) machine.set_cpu_trace(nullptr);
    trace.frame(machine.frame(), machine.ram_crc(), machine.picture_crc());
    const auto [first, last] = opt.snaps.equal_range(frame);
    for (auto it = first; it != last; ++it)
      if (!ibara::write_png(it->second, machine.screen(), ibara::Machine::kScreenWidth,
                            ibara::Machine::kScreenHeight))
        return fail(1, "cannot write the picture " + it->second.string());
  }
  machine.set_cpu_trace(nullptr);
  if (!trace.finish()) return fail(1, "writing the trace " + opt.trace.string() + " failed");
  if (opt.cpu_first != 0 && (machine.cpu_trace_failed() || !cpu_trace.close()))
    return fail(1, "writing the instruction trace " + opt.cpu_trace.string() + " failed");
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
