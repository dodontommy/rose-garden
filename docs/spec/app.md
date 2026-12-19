# The program: RoseGarden.exe

What the player runs. `runner/` is the machine and stays the thing the reference gate checks; the program in `app/`
links the same machine code and adds a window, sound, controls, menus and files. Nothing in `app/` may change what
the machine computes: the reference cases keep passing.

## Command line

`RoseGarden.exe --game PATH [--data DIR] [--selftest OUT]`

- `--game`: a MAME-format `ibara` ROM set, as a zip or a folder. Every file is found by name and checked by size and
  CRC-32 against the values in MAME 0.289's `cv1k.cpp`. A wrong or missing file is named in a message on screen (and
  on stderr); the program never crashes or shows a black window for a bad set. Without `--game`, the menu opens on a
  screen that says how to supply the set (and takes a dropped file).
- `--data`: the one folder for everything the program writes (default: the `RECOMPLAUNCHER_DATA` environment
  variable, else `%APPDATA%/RoseGarden`): `settings.toml`, `saves/` (the board's EEPROM, so scores and operator
  settings last), `states/`, `replays/`, `screenshots/`.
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

One look for the title menu, the pause menu and settings, and it is the look of Ibara and Pink Sweets themselves
(decided by the owner 2026-12-18): the menus should feel drawn by the same hand as the game's character art, title
logo, score table and banners. Study it before drawing anything: `uv run ibara snap` gives reference pictures of the
title screen, the "Today's Heroes" score table, the ship select and the stage banners.

- The vocabulary: gothic-lolita and rococo ornament over steampunk machinery. Roses, thorned vines, lace, ribbons,
  frills, cameo and scroll frames in gilt, quilted and rose-lattice backgrounds, brass pipes and rivets at the edges.
  Deep rose pink, magenta and violet with gold and cream; black only as an accent. Flowing script lettering for
  headings (as in "Today's Heroes"), the kanji 鋳薔薇 in the heavy brushed style of the logo, an ornate serif for
  body text. Soft, glossy and lush, never flat or minimal.
- Motion in keeping: petals drifting, vines growing along frames as a page opens, ribbons unrolling, a gentle shine
  passing over gilt. No glitch or scanline effects, no military or computer-terminal styling.
- The game's own art is the best source and the player owns it: the program may show the running game (attract
  mode, the score table) behind and inside its menus, and may decode pictures from the player's ROM set at run time
  for frames, portraits and backgrounds. Nothing from the ROMs is ever stored in the repository or the release;
  ornament the program ships is drawn by it (shapes, shaders, its own vector or procedural art) in the same style.
- Never the flat rounded grey of a generic tool window, never helper quips. English and Japanese UI text. Every
  screen works with keyboard or pad alone; mouse also works.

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
