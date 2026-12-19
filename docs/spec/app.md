# The program: RoseGarden.exe

What the player runs. `runner/` is the machine and stays the thing the reference gate checks; the program in `app/`
links the same machine code and adds a window, sound, controls, menus and files. Nothing in `app/` may change what
the machine computes: the reference cases keep passing.

## The bar, and what is coming

The owner's words: the front end "needs to be nice - I hate lazy ones with crappy UIs or that are afterthoughts".
The menus are half of what this project is judged on. Every screen is designed, including the ones people usually
skip: first run, a missing or wrong ROM set, no gamepad, an empty replay list, an error. No dead ends, no raw file
paths or error codes as the only message, no placeholder text, no setting that needs a restart without saying so.
Controller-first, 60 frames a second, remembers where the player was, has its own small interface sounds (made by
the program, not taken from the game).

First run is a short guided flow, skippable and never shown twice: welcome, the ROM set's check result, pick the
screen orientation (with a live preview), confirm the controls with a picture of the pad or keyboard, then the title
menu.

This program will hold three games: Ibara (MAME set `ibara`) in the first release, then Ibara Kuro Black Label
(`ibarablk`) and Pink Sweets (`pinkswts`), which run on the same board. Build for that now:

- One table of game descriptors (id, title in English and Japanese, MAME set name, ROM file names with sizes and
  CRC-32s, anything that differs in the machine). No `ibara` constants scattered through the code. `--game` works
  out which game a set is from its contents.
- Everything stored is per game: `{data}/<game id>/saves`, `states`, `replays`, `screenshots`. Settings are global
  with per-game overrides where a game needs them (controls, operator settings).
- The front end is a library: a game-select level above each game's own menu, with that game's art and palette
  taken from its own ROM set. With one game it goes straight to that game's menu, but the level exists, so adding a
  game adds a card, not a redesign. The look (layout, type, motion) is shared; colour and art are per game.
- Later, further ROM sets are supplied from inside the program (Settings, or dropped on the window) and remembered
  in the data folder, as well as by `--game`.

## Command line

`RoseGarden.exe --game PATH [--data DIR] [--selftest OUT]`

- `--game`: a MAME-format `ibara` ROM set, as a zip or a folder. Every file is found by name and checked by size and
  CRC-32 against the values in MAME 0.289's `cv1k.cpp`. A wrong or missing file is named in a message on screen (and
  on stderr); the program never crashes or shows a black window for a bad set. Without `--game`, the menu opens on a
  screen that says how to supply the set (and takes a dropped file).
- `--data`: the one folder for everything the program writes (default: the `RECOMPLAUNCHER_DATA` environment
  variable, else `%APPDATA%/RoseGarden`): `settings.toml`, and per game `<game id>/saves/` (the board's EEPROM, so
  scores and operator settings last), `<game id>/states/`, `replays/`, `screenshots/`.
- `--selftest OUT`: for the gate. No window is shown (a hidden window) and no sound device is opened (SDL's dummy
  audio driver); the program drives itself through its real loop with synthetic input, takes a PNG of each screen at
  the size a 1920x1080 display would show, writes `OUT/selftest.json` (format in `tools/ibtools/smoke.py`) and exits
  0, or non-zero if anything failed. `app/selftest-steps.txt` lists the step names, one a line; each task adds its
  own. A step is only `ok` if the program checked something real (the picture changed, the setting was written and
  read back, the state restored the same machine hash).

## Libraries

SDL3 (zlib licence) for window, GPU drawing, input and sound, fetched by CMake at a pinned release. Small
permissively licensed single-file libraries (stb, miniz, toml++) may be vendored under `app/third_party/` with their
licences; every addition is listed in `THIRD_PARTY.md`. No GPL or LGPL code. Fonts under `app/assets/fonts/` with an
OFL or similar licence file beside them; one must cover Japanese.

## The game on screen

- The board draws 320x240 rotated; the player sees 240x320 upright (tate). Rotation setting: 0, 90, 180, 270, so a
  rotated monitor shows it full-screen.
- Scaling: integer, fit (default) or stretch; sharp pixels by default, optional smoothing; optional scanline/CRT
  filter with strength; brightness.
- Windowed, borderless (default) or exclusive full screen; vsync on by default. The game runs at the board's own
  rate (about 60.02 Hz); sound is resampled to the device and kept in step without audible pitch change.
- Beside the playfield on a wide screen: a side panel area (off, plain, or art drawn by the program itself: no game
  assets are shipped). Later milestones put live information there (rank, hitboxes, input display).

## Controls

Keyboard and any SDL gamepad, both players, rebinding for every action from a menu; sensible defaults (arrows/d-pad
and stick, shot, bomb, formation/option button, start, coin, pause/menu). Per-button rapid fire with a rate in shots
per second, as extra bindable buttons (the arcade panel's own C button stays as it is). Service and test switches
are bindable so the operator menu can be reached. Free-play coin on start is an option.

## Menus

One design for the title menu, the pause menu and settings (decided by the owner 2026-12-18): **our own modern
menu, built from the game's art.** Not a recreation of an old console menu and not imitation ornament: a current,
well-made game menu whose pictures are Ibara's own.

- Modern means: clear hierarchy and generous spacing, large confident type, smooth eased motion and layered depth
  (parallax, soft blur and dimming behind panels), one accent colour system taken from the art (rose pink, violet,
  gold, cream), crisp at any resolution, instantly responsive. Think of the menus of a current well-reviewed console
  re-release of an arcade game, not of a 2005 options screen and not of a tool window.
- The art is the game's: the title logo, the character illustrations and portraits, the roses and frames, the stage
  backgrounds. The player owns it in their ROM set, so the program takes it from there at run time: decode it from
  the ROM files, or run the machine and take it from the blitter's texture memory or the finished picture. Cut it
  out cleanly, scale it well (the art is low resolution: use it at integer scales, as framed panels, or softened as
  backdrops, never smeared across the screen), and compose with it. Nothing from the ROMs is stored in the
  repository or the release. Before the ROM set is supplied, the menu uses plain colour and type in the same layout.
- What the program draws itself (panels, type, highlights, motion) is modern and restrained so the art carries the
  character. Fonts: a clean modern face with Japanese coverage, and one display face that suits the logo (OFL or
  similar). English and Japanese UI text.
- The keynote is the game's 2005 arcade poster, which the owner loves (the title screen in the ROMs is the same
  composition): a crimson sky with dark smoke-like cloud, one huge pale rose in pink-white shading to violet, the
  six Rose sisters as flat navy silhouettes each marked with a red rose emblem, the logo 鋳薔薇 in cream brushed
  kanji with small italic "I BA RA" across a cool grey-teal horizontal band, and warm gold light low in the frame.
  Take the menu's palette and its graphic ideas from it: crimson, navy, pale rose, violet, cream, gold, with the
  grey-teal band as the device that carries titles and the selected item, and flat silhouettes against strong
  colour. The earlier "rose pink, violet, gold, cream" is this palette; crimson and navy lead. The poster itself is
  not shipped: build the look from the title screen's art in the ROMs and the program's own drawing.
- Study the game first: `uv run ibara snap` gives reference pictures of the title screen, the score table, the ship
  select and the stage banners.
- Never helper quips. Every screen works with keyboard or pad alone; mouse also works.

- Title menu: Play, Practice (later), Replays, Settings, Controls, Records (later: achievements and leaderboards),
  Quit. The game's attract mode may run behind it.
- Pause menu (during play): Resume, Save state, Load state, Restart credit, Settings, Controls, Quit to menu.
- Settings pages: Display, Sound (master volume, latency), Controls, Game (operator settings stored in the EEPROM,
  reached through the game's own test menu at first), System (language, data folder, about and licences).

## Player features

- Save states: at least 10 slots with a thumbnail and time; a loaded state continues exactly (same machine hash a
  frame later as without the save/load).
- Replays: every credit is recorded as inputs from power-on (the scenario format's events, plus the clock and EEPROM
  it started from); playing one back reproduces the run exactly; fast-forward during playback.
- Screenshots (native 240x320 PNG, and as shown), frame advance and slow motion while paused, fast-forward.
- Anything that makes a run not a plain credit (state load, slow motion, practice tools) marks the session "casual":
  a flag later used by achievements and leaderboards.

## Not in this milestone

Achievements and leaderboards (Recomp Achievements), practice tools (stage select, rank display, hitboxes), release
packaging. They get their own plans.
