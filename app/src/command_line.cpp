// The command line (docs/spec/app.md, "Command line"; docs/spec/launcher.md, "A pack of three games"):
//
//   RoseGarden [--play ID] [--rom ID=PATH]... [--game PATH] [--data DIR] [--selftest OUT]
//
// Every option takes its value as the next argument or after an equals sign (--play=ibara, --rom=ibara=C:\x.zip):
// RecompLauncher passes a file as one argument with its flag, so that an argument whose file the player did not
// choose is left out whole (its docs, SETUP-INPUTS.md).
#include <string>
#include <string_view>

#include "app.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr const char *kUsage =
    "usage: RoseGarden [--play ID] [--rom ID=PATH]... [--game PATH] [--data DIR] [--selftest OUT]";

// "ibara, ibarablk and pinkswts"
std::string game_ids() {
  std::string out;
  const auto all = games();
  for (size_t i = 0; i < all.size(); ++i) {
    if (i) out += i + 1 == all.size() ? " and " : ", ";
    out += all[i].id;
  }
  return out;
}

std::string unknown_game(std::string_view id, const char *option) {
  return "no game is called `" + std::string(id) + "` (" + option + "); the games are " + game_ids();
}

}  // namespace

std::string parse_options(int argc, char **argv, Options &out) {
  bool data = false;
  if (argc > 1) out.args.assign(argv + 1, argv + argc);
  for (int i = 1; i < argc; ++i) {
    std::string name = argv[i], value;
    bool has_value = false;
    if (name.rfind("--", 0) == 0) {
      if (const size_t eq = name.find('='); eq != std::string::npos) {
        value = name.substr(eq + 1);
        name.resize(eq);
        has_value = true;
      }
    }
    if (name != "--game" && name != "--data" && name != "--selftest" && name != "--play" && name != "--rom" &&
        name != "--selftest-child")
      return "unknown option `" + name + "`; " + kUsage;
    if (!has_value) {
      if (i + 1 >= argc) return "option " + name + " needs a value; " + kUsage;
      value = argv[++i];
    }
    if (value.empty()) return "option " + name + " needs a value; " + kUsage;
    if (name == "--game") {
      if (out.game) return "option --game given twice";
      out.game = path_from_utf8(value);
    } else if (name == "--data") {
      if (data) return "option --data given twice";
      out.data = path_from_utf8(value);
      data = true;
    } else if (name == "--selftest") {
      if (out.selftest) return "option --selftest given twice";
      out.selftest = path_from_utf8(value);
    } else if (name == "--selftest-child") {
      // Hidden: the log's self-test starting the program again (log_selftest.cpp).
      if (value != "log-start" && value != "crash-fault" && value != "crash-terminate" && value != "crash-exception")
        return "unknown option `" + name + "`; " + kUsage;
      out.selftest_child = value;
    } else if (name == "--play") {
      if (out.play) return "option --play given twice";
      if (!game_by_id(value)) return unknown_game(value, "--play");
      out.play = value;
    } else {
      // --rom ID=PATH: a game's ROM set, zip or folder. Any game the program knows may be given one, a game a later
      // release plays too: its set is kept for it.
      const size_t eq = value.find('=');
      if (eq == std::string::npos || eq == 0 || eq + 1 == value.size())
        return "option --rom takes a game and its ROM set, as --rom ibara=C:\\roms\\ibara.zip; " + std::string(kUsage);
      const std::string id = value.substr(0, eq);
      if (!game_by_id(id)) return unknown_game(id, "--rom");
      if (out.roms.count(id)) return "option --rom given twice for " + id;
      out.roms[id] = path_from_utf8(value.substr(eq + 1));
    }
  }
  if (!out.selftest_child.empty() && !out.selftest) return "unknown option `--selftest-child`; " + std::string(kUsage);
  if (!data) out.data = default_data_dir();
  return {};
}

}  // namespace rg
