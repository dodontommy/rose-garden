# Rose Garden

Rose Garden is a native PC version of Cave's arcade shooter **Ibara** (2005), made by static recompilation of the
arcade board's program. It is in development: nothing is playable yet.

### This repository and its releases contain no game data. You need your own Ibara ROM set to play.

## How to play

Not yet. When there is a release:

1. Have your own dump of the Ibara arcade board as the ROM set MAME calls `ibara` (`ibara.zip`).
2. Unzip the release anywhere and start `RoseGarden.exe`.
3. Point it at `ibara.zip` once. It checks every file in the set and tells you if one is wrong.

## What it is

The arcade board (Cave CV1000) has one SH-3 processor, a 2D blitter and a sound chip. Rose Garden translates the
game's SH-3 program into C++ ahead of time and runs it on a small reimplementation of that hardware. It is not an
emulator and runs no other game.

The goal is the arcade game exactly, slowdown included, and then practice tools, a rank display and the later
versions of the game.

## How it is made

Rose Garden is built by its author with AI coding agents (Anthropic's Claude) under automated checks. Every change is
compared with MAME, frame by frame: the work memory and the picture must be identical for the same inputs. The
hardware layer adapts MAME's BSD-3-Clause CV1000 code (see [THIRD_PARTY.md](THIRD_PARTY.md)).

## Licence

BSD 3-Clause ([LICENSE](LICENSE)). Rose Garden is not affiliated with or endorsed by Cave. Ibara is a trademark of
its owner.
