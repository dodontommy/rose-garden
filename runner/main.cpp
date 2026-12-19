// ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT   (docs/spec/trace-format.md)
// Runs the game from power-on without a window and writes one trace line per video frame.
// Exit 0 when frame N is written, 2 for a bad command line or ROM set, 1 if the trace cannot be written.
#include <charconv>
#include <cstdint>
#include <cstdio>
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
#include "roms.h"
#include "trace.h"

namespace {

constexpr const char *kUsage = "usage: ibara-headless --rom-dir DIR --inputs FILE --frames N --trace OUT";

struct Options {
  std::filesystem::path rom_dir, inputs, trace;
  uint64_t frames = 0;
};

struct InputEvent {
  uint64_t frame;
  ibara::Button button;
  bool down;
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
    if (name != "--rom-dir" && name != "--inputs" && name != "--frames" && name != "--trace")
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
  out.rom_dir = std::filesystem::path(given["--rom-dir"]);
  out.inputs = std::filesystem::path(given["--inputs"]);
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

int run(int argc, char **argv) {
  Options opt;
  if (std::string e = parse_options(argc, argv, opt); !e.empty()) return fail(2, e);
  std::vector<InputEvent> events;
  if (std::string e = read_inputs(opt.inputs, events); !e.empty()) return fail(2, e);

  ibara::Roms roms;
  try {
    roms = ibara::Roms::load(opt.rom_dir);
  } catch (const ibara::RomError &e) {
    return fail(2, e.what());
  }
  ibara::Machine machine(std::move(roms));

  ibara::TraceWriter trace(opt.trace);
  if (!trace.ok()) return fail(1, "cannot write the trace " + opt.trace.string());
  size_t next = 0;
  for (uint64_t frame = 1; frame <= opt.frames; ++frame) {
    for (; next < events.size() && events[next].frame == frame; ++next)
      machine.set_button(events[next].button, events[next].down);
    machine.run_frame();
    trace.frame(machine.frame(), machine.ram_crc(), machine.picture_crc());
  }
  if (!trace.finish()) return fail(1, "writing the trace " + opt.trace.string() + " failed");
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
