<h1 align="center">Rose Garden</h1>

<p align="center">
  <b>Cave's Ibara trilogy as a native PC program.</b><br>
  Ibara · Ibara Kuro Black Label · Pink Sweets: Ibara Sorekara
</p>

<p align="center">
  <i>In development. There is no release to download yet.</i>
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

| Game | Arcade release | ROM set (MAME name) | Status |
|---|---|---|---|
| Ibara | 2005 | `ibara` | Playable; matches the reference |
| Ibara Kuro Black Label | 2006 | `ibarablk` | In progress |
| Pink Sweets: Ibara Sorekara | 2006 | `pinkswts` | In progress |

All three run on the same arcade board (Cave CV1000), so they share one program and one install. You only need
the sets for the games you own.

## A look around

| | |
|:---:|:---:|
| <img src="docs/images/games.jpg" alt="Game select" width="420"><br><sub>One card per game</sub> | <img src="docs/images/play.jpg" alt="In play" width="420"><br><sub>In play, with side panels cut from the game's art</sub> |
| <img src="docs/images/settings.jpg" alt="Display settings" width="420"><br><sub>Display settings with a live preview</sub> | <img src="docs/images/controls.jpg" alt="Controls" width="420"><br><sub>Rebinding for keyboard and pads, with rapid fire</sub> |
| <img src="docs/images/states.jpg" alt="Save states" width="420"><br><sub>Ten save-state slots</sub> | <img src="docs/images/replays.jpg" alt="Replays" width="420"><br><sub>Every credit recorded and replayable</sub> |
| <img src="docs/images/pause.jpg" alt="Pause menu" width="420"><br><sub>The pause menu</sub> | <img src="docs/images/game-data.jpg" alt="Game data panel" width="420"><br><sub>ROM set check, file by file</sub> |

The menus are set in the games' own lettering and built from art taken from your ROM set when the program runs.
None of it is stored in this repository beyond these screenshots.

## What it does

**The arcade game, as the board runs it**
- Picture, sound and slowdown follow the arcade hardware as MAME 0.289's interpreter models it.
- Upright or rotated screens, whole-number scaling, scanline and arcade-monitor filters.
- The operator menu, with scores and settings kept between sessions.

**Around the game**
- Save states with ten slots, each with a thumbnail.
- A replay of every credit, played back exactly.
- Fast-forward, slow motion and frame advance. Credits that use them, or a loaded state, are marked *Casual*.
- Full rebinding for keyboard and two pads, with rapid fire at a chosen rate.
- Import and export of MAME's score file.
- English and Japanese, with translations as plain files anyone can add.

**Being built now**
- The CPU's cache timing, so busy scenes slow down as they do in standard MAME.
- Gadgets beside the playfield: rank, medal value, item order, slowdown, inputs, boss health.
- Black Label and Pink Sweets.
- Achievements and leaderboards.
- A RecompLauncher package with one-step setup.

## How to play

Not yet. When there is a release:

1. Have your own ROM set for the game, as MAME names it (for Ibara, `ibara.zip`).
2. Unzip the release anywhere and start `RoseGarden.exe`, or install it through RecompLauncher.
3. Choose your ROM set once. Every file is checked, and a wrong or incomplete set is named file by file.

## How it works

The board has one SH-3 processor, a 2D blitter and a sound chip. Rose Garden is a small reimplementation of that
one board, written for these games only, with the hardware layer adapted from MAME's BSD-3-Clause CV1000 code.

Today the game's SH-3 program runs on an interpreter inside that layer. The project was designed around
translating the program to C++ ahead of time; that translator is not built yet, and the interpreter already runs
the game at close to three times real speed on one core.

### How it is checked

Nothing is accepted because it looks right. For the same inputs, each video frame of the machine is compared with
MAME's:

| What | Compared with | How closely |
|---|---|---|
| Work memory (8 MB) | MAME's interpreter | Identical, every frame |
| Picture | MAME's interpreter | Identical, every frame |
| Sound | MAME's recorded output | Identical, every sample |

The longest case is a five-minute played session of 18,000 frames. The program around the machine has its own
hidden self-test, which drives every screen and saves a picture of each.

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

## Licence and credits

BSD 3-Clause ([LICENSE](LICENSE)). Third-party code is listed in [THIRD_PARTY.md](THIRD_PARTY.md).

- The hardware layer adapts files from [MAME](https://github.com/mamedev/mame) that are under BSD-3-Clause.
- The blitter's timing follows "CV1000 Blitter Research" by buffi, through MAME's implementation of it.

Rose Garden is not affiliated with or endorsed by Cave. Ibara and Pink Sweets are trademarks of their owners.
