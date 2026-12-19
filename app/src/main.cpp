// RoseGarden --game PATH [--data DIR] [--selftest OUT]
// Plays Ibara from the player's ROM set in a window with sound, controls and menus (docs/spec/app.md).
// Exit 0 when the player quits; 2 for a bad command line (or, under --selftest, a ROM set that cannot be played);
// under --selftest 1 if a step failed.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <exception>
#include <string>

#include "app.h"

int main(int argc, char *argv[]) {
  try {
    rg::Options options;
    if (std::string e = rg::parse_options(argc, argv, options); !e.empty()) {
      std::fprintf(stderr, "RoseGarden: %s\n", e.c_str());
      bool hidden = false;  // the self-test shows no window, not even this one
      for (int i = 1; i < argc; ++i) hidden = hidden || std::string(argv[i]) == "--selftest";
      if (!hidden) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Rose Garden", e.c_str(), nullptr);
      return 2;
    }
    if (options.selftest) {
      const int code = rg::run_selftest(options);
      std::fprintf(stderr, "RoseGarden: self-test finished, exit %d\n", code);
      return code;
    }
    rg::App app(std::move(options));
    return app.run();
  } catch (const std::exception &e) {
    std::fprintf(stderr, "RoseGarden: %s\n", e.what());
    return 1;
  }
}
