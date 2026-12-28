<h1 align="center">Rose Garden</h1>

<p align="center">
  <b>Cave's Ibara trilogy as a native PC program.</b><br>
  Ibara · Ibara Kuro Black Label · Pink Sweets: Ibara Sorekara
</p>

<p align="center">
  <a href="https://github.com/dodontommy/rose-garden/releases/latest"><b>Download the latest release</b></a>
  · Windows x64 · Linux x86_64 (tarball or AppImage) · macOS (Apple Silicon or Intel) · also on RecompLauncher
</p>

<p align="center">
  <img src="docs/images/title.jpg" alt="Rose Garden's title menu for Ibara" width="860">
</p>

---

Rose Garden runs the arcade versions of three Cave shooters from your own ROM sets, checked against MAME frame by
frame, inside a front end built from the games' own art and lettering.

> **This repository and its releases contain no game data.** You need your own dump of each arcade board you want
> to play.

## The games

| Game | Arcade release | ROM set (MAME 0.289 name) | Version |
|---|---|---|---|
| Ibara | 2005 | `ibara` | Japan, 2005/03/22 MASTER VER.., '06. 3. 7 ver. |
| Ibara Kuro Black Label | 2006 | `ibarablk` | Japan, 2006/02/06. MASTER VER. |
| Pink Sweets: Ibara Sorekara | 2006 | `pinkswts` | Japan, 2006/04/06 MASTER VER.... |

All three run on the same arcade board (Cave CV1000), so they share one program and one install. You only need
the sets for the games you own.

## How to play

1. Have your own ROM set for the game, as MAME names it (for Ibara, `ibara.zip`). A zip or an unzipped folder
   both work.
2. Either install Rose Garden through [RecompLauncher](https://recomplauncher.com), or download it from
   [Releases](https://github.com/dodontommy/rose-garden/releases/latest): on Windows unzip the `-windows-x64.zip`
   anywhere and start `RoseGarden.exe`; on Linux (glibc 2.35 or newer, as on SteamOS 3) unpack the
   `-linux-x86_64.tar.gz` into a folder and start `./RoseGarden`, or keep the `-linux-x86_64.AppImage` and start it.
   On a Mac (macOS 13 or newer) unzip the `-macos-arm64.zip` (Apple Silicon) or `-macos-x64.zip` (Intel) and move
   `RoseGarden.app` where you like. The app is not notarized by Apple, so the first time you open it yourself,
   Control-click (or right-click) it and choose Open, then Open again; on macOS 15 and newer, if no Open is offered,
   choose Open Anyway under System Settings, Privacy & Security. After that it opens like any other app. When
   RecompLauncher starts it, none of this is needed.
3. Choose your ROM set once. Every file is checked, and a wrong or incomplete set is named file by file.

## A look around

| | |
|:---:|:---:|
| <img src="docs/images/games.jpg" alt="Game select" width="420"><br><sub>One card per game</sub> | <img src="docs/images/play-gadgets.jpg" alt="Ibara in play with gadgets" width="420"><br><sub>Ibara, with gadgets beside the playfield</sub> |
| <img src="docs/images/museum.jpg" alt="The Collection page's pictures" width="420"><br><sub>Collection: each game's pictures, music and records</sub> | <img src="docs/images/black-label.jpg" alt="Ibara Kuro Black Label in play" width="420"><br><sub>Ibara Kuro Black Label</sub> |
| <img src="docs/images/pink-title.jpg" alt="Pink Sweets title menu" width="420"><br><sub>Each game has its own menus</sub> | <img src="docs/images/pink-sweets.jpg" alt="Pink Sweets in play" width="420"><br><sub>Pink Sweets: Ibara Sorekara</sub> |
| <img src="docs/images/practice.jpg" alt="The Practice page" width="420"><br><sub>Practice: take over one of your own runs</sub> | <img src="docs/images/replay-bar.jpg" alt="A replay with its bar of moments" width="420"><br><sub>Any moment of a replay at a press; enemy bullets outlined</sub> |
| <img src="docs/images/shared-runs.jpg" alt="The Replays page's top scores" width="420"><br><sub>Replays: runs other players shared (made-up names)</sub> | <img src="docs/images/records.jpg" alt="The Collection page's records" width="420"><br><sub>Achievements and leaderboards, in Collection</sub> |

The menus are set in the games' own lettering and built from art taken from your ROM set when the program runs.
None of it is stored in this repository beyond these screenshots. The play pictures were taken by the program's
fast-forwarded self-test, so their speed readout is above 60.

## What it does

**The arcade game, as the board runs it**
- Picture and sound match MAME 0.289's, frame for frame and sample for sample.
- Slowdown follows MAME's standard timing, including the CPU's cache, so busy scenes drag as they do there.
- The game's program runs as machine code made on your computer as it plays (see below).
- The operator menu, with scores and settings kept between sessions.

**Around the game**
- Choose the screen the game is on, and give the gadgets a screen of their own. Upright screens get layouts of
  their own; handhelds of 1280 x 800 work with a pad alone, and a sleep pauses play. Turned pictures, whole-number
  scaling, scanline and arcade-monitor filters.
- Gadgets read from the game's own memory: speed, inputs, rank, medal chain, bombs, Drop Order, boss health and
  time, score pace (Black Label has shot power, Pink Sweets ships in stock, shield and ship speed).
- Enemy bullets can be outlined or recoloured (off by default). Only the picture changes.
- Run-ahead (off by default) shows the game's answer to a press 1 or 2 frames sooner, as far as the computer keeps
  full speed. The credit is the same, frame for frame.
- The Collection: each game's pictures and music, made from your ROM set, and your achievements and best scores.
- Save states with ten slots. Fast-forward, slow motion and frame advance. Credits that use them, or a loaded
  state, are marked *Casual*.
- Full rebinding for keyboard and two pads, with rapid fire; import and export of MAME's score file; English and
  Japanese, with translations as plain files anyone can add.
- In RecompLauncher: one-step setup, the game's settings on its page there, and a mark for a known good ROM set.
  Achievements and leaderboards are built in too, and count there once the launcher has published the games' lists.
  Casual credits and replays never count.

**Practice and replays**
- Practice from any stage or boss, with the ship, lives, bombs, power and rank you choose, or take over one of your
  replays at any moment. Always *Casual*. A challenge is a practice start with rules the program checks as you
  play, shared as a small file.
- Race a ghost: your best run or a friend's, a pale copy of the game's own ship beside yours.
- A replay of every credit, played back exactly; a bar of its stages, bosses and lives lost reaches any moment at a
  press. After a credit, the story of its rank: what raised it, what lowered it, and when.
- One button saves the last 15, 30 or 60 seconds as a video while play goes on.

**Shared runs**
- An online board of replays for each game: top scores and newest, to watch, race or practise from. Share one of
  yours from the Replays page and it gets a code of eight letters and digits; the first share says what is sent
  (below). A run is listed once the board has played it through on Rose Garden to the same end and score, as a plain
  credit on the game's own settings; the check proves the score, not the hands. Remove your own from the replays
  page.

## How it works

The board has one SH-3 processor, a 2D blitter and a sound chip. Rose Garden is a small reimplementation of that
one board, written for these games only, with the hardware layer adapted from MAME's BSD-3-Clause CV1000 code.

The game's SH-3 program, from your own ROM set, is turned into machine code on your computer, in memory, as the game
runs, a block at a time ([SLJIT](https://github.com/zherczeg/sljit) writes it, for x86-64 or arm64). Nothing of
that code is shipped with Rose Garden or written to disk. The interpreter remains, as the reference the recompiler
is checked against, and as the fallback where a system does not let a program make code: the game is the same
there, only slower. System > About says which one runs.

On one PC (16 logical cores, Windows 11), the emulated board alone, with no window or sound, ran each game's
five-minute session at 674-753 frames a second on the recompiler and 304-360 on the interpreter, in the timing
players use (with the CPU's cache), against the arcade's 60. On one Windows 11 PC, with a 60 Hz display made up by
the self-test, a press reached the refresh that shows its frame in 12.1 ms on average (41.6 ms in 0.2.0); the
game answers two frames later, as the board does, so about 45 ms in all, or 22 ms with run-ahead at 2,
before the screen's own delay. Each of those figures is one PC's, not a promise for yours.

### How it is checked

Nothing is accepted because it looks right. For the same inputs, each video frame of the machine is compared with
MAME's, for all three games:

| What | Compared with | How closely |
|---|---|---|
| Work memory (8 MB) | MAME's interpreter | Identical, every frame |
| Picture | MAME's interpreter | Identical, every frame |
| Sound | MAME's recorded output | Identical, every sample |
| Slowdown (pace) | MAME's recompiler | Every picture within 4 frames |
| The recompiler: work memory, picture and sound | The interpreter, given the same inputs | Identical, every frame of every scenario |
| Whole games, from power-on through the ending | MAME's interpreter | Identical work memory, picture and sound, every frame |

The longest case for each game is a five-minute played session of 18,000 frames. The whole games are one credit of
each, played to its ending by a bot and kept as fixed inputs, 371,715 frames in all, in MAME's interpreter timing;
the bot's ships in stock are written back once a second, and a credit lost, player 2 and the second loop are not
covered. In the cache timing the same inputs follow MAME's recompiler frame for frame for 16,000 frames of Ibara and
28,000 of Black Label, until one frame of slowdown lands differently and the credit goes another way; Pink Sweets
shows only about half of its pictures there.

The recompiler has been compared with the interpreter over the games themselves on Windows, Linux and a Mac (Apple
Silicon), and on that Mac all three games' cases give the same work memory, picture and sound as on the PC, every
frame. The program around the machine has its own hidden self-test, which drives every screen and plays scripted
credits of all three games, saving a picture of each screen; it runs with the real games on the PC and on the Mac
and passes on both. The credits compared between the two press the same, frame by frame; some end a few frames apart,
where the script waits on a file written in the background.

Not tried yet: a person playing on a Mac (sound, a pad, full screen); the Intel Mac app on an Intel Mac (only
through Rosetta 2); Linux with a display and sound, on a desktop or a Steam Deck (it has run in a container and on a
Linux computer with neither); a real handheld's sleep, which the self-test makes up; the time from a press to the
light, which needs a camera; clips on Discord or a phone.

### How it is made

Rose Garden is built by its author with AI coding agents (Anthropic's Claude). Every change is written by an
agent, gated by the checks above, and reviewed by a second agent before it is merged.

## Building

Windows, MSVC, CMake, Ninja and [uv](https://docs.astral.sh/uv/). MAME 0.289 and a ROM set are needed only to run
the checks.

```
uv run ibara build      # build into build/release
uv run ibara check      # compare the machine with MAME
```

`ibara.local.example.toml` shows where to point the checks at MAME and your ROM set.

The Linux build and its release run in a Docker container (`uv run python packaging/linux/build.py --package`):
see [packaging/README.md](packaging/README.md).

The Mac build runs on a Mac with Xcode's command-line tools, CMake and Python 3
(`python3 packaging/macos/build.py`): it makes `RoseGarden.app` for Apple Silicon and Intel, and its two release
zips. The same page says how.

## Licence and credits

BSD 3-Clause ([LICENSE](LICENSE)). Third-party code is listed in [THIRD_PARTY.md](THIRD_PARTY.md).

- The hardware layer adapts files from [MAME](https://github.com/mamedev/mame) that are under BSD-3-Clause.
- The blitter's timing follows "CV1000 Blitter Research" by buffi, through MAME's implementation of it.

Rose Garden is not affiliated with or endorsed by Cave. Ibara and Pink Sweets are trademarks of their owners.

## What goes over the network

- **The update check**: one request to GitHub for the newest release, at each start and when you choose Check for
  updates now. Settings > System turns it off; under RecompLauncher it is not made.
- **The replay board**, only when you turn to the shared runs (Replays), share a run or remove one of yours. Each
  time it first reads the board's address (`board.json` here). Opening asks the board for its lists or a run,
  carrying only the program's name and version. Sharing sends what the Share page lists: every button press of the
  run from power-on; the board's clock at power-on, which is the date and time, to the second, that the game was
  started on your computer; the board's memory at power-on (the game's settings and its score table, initials and
  all); the score and stage; the name you choose and the program's version. No file name, folder or name of your
  computer. Removing sends the run's code and the key kept for it in your data folder.

Nothing else is sent. Achievements and scores go only to RecompLauncher, when it started the game.

## The log file

Each start writes `rose-garden.log` in the data folder (`%APPDATA%\RoseGarden` on Windows,
`~/.local/share/RoseGarden` on Linux, `~/Library/Application Support/RoseGarden` on a Mac, or the launcher's data folder
for the game), keeping the start before's as `rose-garden.old.log`. Attach it to a problem report: it holds no names,
and Rose Garden never sends it anywhere.
