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
   anywhere and start `RoseGarden.exe`; on Linux (glibc 2.35 or newer, a Steam Deck included) unpack the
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
| <img src="docs/images/play.jpg" alt="Ibara in play" width="420"><br><sub>Or with nothing but the game's side art</sub> | <img src="docs/images/black-label.jpg" alt="Ibara Kuro Black Label in play" width="420"><br><sub>Ibara Kuro Black Label</sub> |
| <img src="docs/images/pink-title.jpg" alt="Pink Sweets title menu" width="420"><br><sub>Each game has its own menus</sub> | <img src="docs/images/pink-sweets.jpg" alt="Pink Sweets in play" width="420"><br><sub>Pink Sweets: Ibara Sorekara</sub> |
| <img src="docs/images/records.jpg" alt="Records" width="420"><br><sub>Achievements and leaderboards</sub> | |

The menus are set in the games' own lettering and built from art taken from your ROM set when the program runs.
None of it is stored in this repository beyond these screenshots. The play pictures were taken by the program's
fast-forwarded self-test, so their speed readout is above 60.

## What it does

**The arcade game, as the board runs it**
- Picture and sound match MAME 0.289's, frame for frame and sample for sample.
- Slowdown follows MAME's standard timing, including the CPU's cache, so busy scenes drag as they do there.
- The game's program runs as machine code made on your computer as it plays (see below).
- Upright or rotated screens, whole-number scaling, scanline and arcade-monitor filters.
- The operator menu, with scores and settings kept between sessions.

**Around the game**
- Gadgets beside the playfield, read from the game's own memory: speed, inputs, rank, medal chain, bombs, Drop
  Order (the item the next carrier or count of kills gives, and the ones after it), boss health and time, score
  pace. Each game shows the ones that make sense for it; Black Label has shot power in place of rank, and Pink
  Sweets has ships in stock, shield and ship speed.
- Save states with ten slots, each with a thumbnail.
- A replay of every credit, played back exactly.
- Fast-forward, slow motion and frame advance. Credits that use them, or a loaded state, are marked *Casual*.
- Full rebinding for keyboard and two pads, with rapid fire at a chosen rate.
- Import and export of MAME's score file.
- English and Japanese, with translations as plain files anyone can add.
- In RecompLauncher: one-step setup, and achievements and leaderboards for each game. Casual credits and replays
  never count.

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
players use (with the CPU's cache), against the arcade's 60. Those figures are that PC's, not a promise for yours.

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

The longest case for each game is a five-minute played session of 18,000 frames. The recompiler has been compared
with the interpreter over the games themselves on Windows, Linux and a Mac (Apple Silicon), and on that Mac all three
games' cases give the same work memory, picture and sound as on the PC, every frame. The program around the machine has
its own hidden self-test, which drives every screen and plays scripted credits of all three games, saving a picture of
each screen; it runs with the real games on the PC and on the Mac and passes on both. The credits compared between the
two press the same, frame by frame; some end a few frames apart, where the script waits on a file written in the
background.

Not tried yet: a person playing on a Mac (sound, a pad, full screen); the Intel Mac app on an Intel Mac (it has run
only through Rosetta 2); Linux on a desktop or a Steam Deck (it has run only in a container, with no display or sound
device).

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

## The log file

Each start writes `rose-garden.log` in the data folder (`%APPDATA%\RoseGarden` on Windows,
`~/.local/share/RoseGarden` on Linux, `~/Library/Application Support/RoseGarden` on a Mac, or the launcher's data folder for the game), keeping the start before's as
`rose-garden.old.log`. Attach it to a problem report: it holds no names, and nothing is ever sent anywhere.
