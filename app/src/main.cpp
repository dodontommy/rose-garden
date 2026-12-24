// RoseGarden --game PATH [--data DIR] [--selftest OUT]
// RoseGarden --game ZIP --check-replay FILE   (the replay board's check, replay_check.h: one line of JSON)
// Plays Ibara from the player's ROM set in a window with sound, controls and menus (docs/spec/app.md).
// Exit 0 when the player quits; 2 for a bad command line (or, under --selftest, a ROM set that cannot be played);
// under --selftest 1 if a step failed, and 3 (or the start's own code) if a start could not open its window, renderer
// or anything else it needs, with why on stderr.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <csignal>
#include <cstdio>
#include <exception>
#include <string>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

#include "app.h"
#include "replay_check.h"
#include "run_log.h"
#include "selftest_groups.h"

int main(int argc, char *argv[]) {
  // The replay check (replay_check.h): no window, sound, settings, data folder or log; one line on stdout.
  if (const int code = rg::check_replay_main(argc, argv); code >= 0) return code;
#ifdef __APPLE__
  // The achievements library reaches RecompLauncher over a Unix socket (RL_SESSION); a launcher that goes away while a
  // line is being written must end that line with an error, not the game: macOS signals a write to a closed socket
  // with SIGPIPE, which would end the program.
  std::signal(SIGPIPE, SIG_IGN);
  // After a start that ended badly (a crash, or one killed), macOS restores the program's windows at the next start and
  // first asks whether to, in a dialog the start waits on: a player sees a question about windows the program never
  // keeps, and the self-test (whose log-crash group crashes three starts on purpose) waits until its limit. The program
  // keeps no window state, so it asks macOS for none, in its own preferences, before SDL opens anything.
  CFPreferencesSetAppValue(CFSTR("ApplePersistenceIgnoreState"), kCFBooleanTrue, kCFPreferencesCurrentApplication);
  CFPreferencesSetAppValue(CFSTR("NSQuitAlwaysKeepsWindows"), kCFBooleanFalse, kCFPreferencesCurrentApplication);
  CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
#endif
  // What is printed on stderr (the machine's warnings too) and a crash are written in the log (run_log.h), once one is
  // open.
  rg::runlog::capture_stderr();
  rg::runlog::install_crash_handlers();
  try {
    rg::Options options;
    if (std::string e = rg::parse_options(argc, argv, options); !e.empty()) {
      // No data folder is known yet, so no log: stderr and the message box say it.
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
    // App::run has written it in the log as it ended.
    std::fprintf(stderr, "RoseGarden: %s\n", e.what());
    return 1;
  } catch (...) {
    std::fprintf(stderr, "RoseGarden: the program stopped on an error of an unknown kind\n");
    return 1;
  }
}
