# Ibara: native port by static recompilation

Approved in conversation 2026-12-18.

## Goal

Cave's arcade Ibara (CV1000, the MAME set `ibara`) as a native PC program listed on RecompLauncher. First an
arcade-perfect port; later practice tools, a rank display, and Ibara Kuro Black Label and Pink Sweets (same board).

Non-goals for the first release: the PS2 port's Arrange mode, other CV1000 games, any change to how the game plays.

## Why the arcade version

It is the real game, and its hardware is small: one SH-3, a 2D blitter, a sound chip, no operating system. The PS2
conversion has its own slowdown and picture, and would need a PS2 hardware layer underneath.

## Approaches considered

- **A. Static recompilation on a small CV1000 layer (chosen).** The SH-3 program is translated ahead of time into
  C++, one function per original function, keeping cycle counts. It runs on a purpose-built layer: blitter and sound
  chip adapted from MAME's BSD-3-Clause code, NAND, clock/EEPROM chip, inputs. Checkable against MAME frame by frame,
  and later features only need to read and write known memory.
- **B. Full rewrite in readable C++.** The best code to change, many times the work, and every function can drift
  from the arcade. Reachable later from A by lifting functions one at a time.
- **C. MAME trimmed to one game.** Fastest, but an emulator in a box.

**Changed 2026-12-22 (the owner's choice).** The program is not translated to C++ ahead of time: a player has no
compiler, and C++ made from the ROM cannot be shipped. It is turned into machine code in memory, on the player's PC,
from the player's own set, as it first runs (SLJIT; `runner/recomp/`), with the interpreter as reference and
fallback. Cycle counts, the hardware layer and the frame-by-frame checks stay as below.

## Shape

- `runner/recomp/` (C++20): the recompiler. Nothing it makes is stored.
- `runner/` (C++20): the machine (memory, devices, scheduling), the headless runner `ibara-headless`, later the
  SDL3 window, sound, rotation and settings.
- `tools/ibtools/`, `checks/`, `scenarios/`: the gate (see `trace-format.md`).

## What "arcade-perfect" means, in order

1. The runner's work RAM and picture equal MAME's interpreter at every video frame, for every scenario we have.
2. The same for sound output.
3. Where MAME's timing is in doubt (it flags CV1000 timing as imperfect, and its two CPU modes disagree), footage
   from the owner's arcade board decides.

## Milestones

0. Harness proven end to end on a trivial runner task.
1. Boot to the title screen and the attract demo, matching frame for frame.
2. A full credit with inputs, matching, slowdown included.
3. Sound.
4. Window, rotation, controls, settings, saves.
5. RecompLauncher packaging (`recomplauncher.json`, ROM set check, release).

## How work is done

foreman runs each task as its own headless session: cases declared and shown to fail, implementation, one read-only
review by a different model. `CLAUDE.md` holds the rules; `docs/foreman/prompts/` the roles.
