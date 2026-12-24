# Whole games

Each of the three games played from power-on through one credit to its ending, by our machine and by MAME, and
compared frame by frame. What was found is in `docs/notes/findings.md`, "Whole games".

## The lists

`GAME.list` (`ibara`, `ibarablk`, `pinkswts`) is everything a run needs besides the ROM set: the buttons held in each
frame and the writes to work RAM that keep the ship in play. They are inputs, not game data. Lines:

    game ibara
    frames 98149
    P <first> <every> <last> <ADDR>:<HEX>   the bytes written before frames first, first+every, ... up to last
    I <frames> <buttons>                    a run of frames with these buttons held (from frame 1, in order)

Buttons are letters: `c` coin 1, `s` start 1, `u d l r` player 1's stick, `1 2 3 4` player 1's buttons, `-` none.
Lines starting `#` are comments: the bot's log of the credit (stages, bosses, the end).

`whole-game-bot` (bot.cpp) made them: it plays a credit on the machine, reading work RAM after each frame to choose the
next frame's buttons (the shot held, the stick toward the enemy worth most, a bomb at a boss), and writes the list.
It runs once; neither ibara-headless nor MAME runs it. The cheat is one `P` line: player 1's ships in stock written
back to what the credit started with, once a second, from the credit's start to its end.

A write of `P` lands at the same instant in both programs: ibara-headless (`--pokes FILE`) writes it before the
frame runs, right after the line of the frame before is taken; MAME's script (`trace.lua`) writes it in the
frame-done callback of the frame before, right after hashing it, which is where the reference takes its line.

## Commands

    uv run python runner/whole_game/whole_game.py bot GAME...          make GAME.list (and check it replays the bot)
    uv run python runner/whole_game/whole_game.py mame GAME... [--drc] MAME plays the lists; traces kept
    uv run python runner/whole_game/whole_game.py compare GAME...      every frame against MAME's interpreter, + sound
    uv run python runner/whole_game/whole_game.py compare --pace GAME  cache timing against MAME's recompiler
    uv run python runner/whole_game/whole_game.py crcs GAME...         GAME.crc from MAME's interpreter trace
    uv run python runner/whole_game/whole_game.py replay [GAME...]     our machine alone against GAME.crc

`--frames N` gives `mame` and `compare` the first N frames only, to work on a short piece; `--list FILE` another list;
`--segment N` MAME's segments of N frames; `mame --sound` also makes MAME's sound; `compare --no-sound` leaves it out.

MAME runs as `tools/ibtools/oracle.py` runs it (its flags, the clock pinned by a recording, two passes), with this
folder's `trace.lua` in pass 2, but in pieces: a whole game takes MAME hours on a busy PC, longer than one command or
session lasts here. A chain of short untraced processes (several times as fast as traced ones) saves MAME's state
every 10,000 frames; then the segments are traced side by side, each from its state, and the whole trace is put
together. A segment starts from the state saved two frames before its first frame and runs the frame between
untraced, because a state holds no screen bitmap and a frame's `fb` hashes the drawing of the frame before; and
before it loads that state it runs one frame from power-on with the buttons of that frame set, because buttons set
from a script reach the game only through MAME's next input update and are not in a state. The sound is one
untraced run from power-on to the end (after a state is loaded MAME writes its sound file at 48 kHz, resampled).
MAME's recompiler (`--drc`, for the pace) is never started from a state: a state holds no recompiled code, and the
cycles the recompiler counts depend on where its blocks begin, so each of its pieces (25,000 frames) runs from
power-on, untraced up to the piece, playing one recording of the whole list.
Every piece is kept in the main tree's `corpus/whole_game/parts/`, named by MAME's version, the ROM set, the scripts,
the clock and the list, and made only when missing, so a run that was stopped goes on where it was. MAME holds no
slot and runs at idle priority (the conductor's rule); the runner holds a slot (`ibtools.slots`) at low priority.

**After a change to the machine**, `replay` plays all three lists on our machine (the recompiler engine by default,
which computes the interpreter's frames; `--engine interpreter` for the interpreter itself) side by side and
compares work RAM and picture CRCs once a second with `GAME.crc`, MAME's own; it names the first second that
differs. The machine's own time, about 0.7 to 2.5 ms a frame: 3 to 8 minutes for all three side by side on a
busy PC (docs/notes/findings.md, "Whole games").
