# ibara

A native PC port of Cave's arcade game Ibara (CV1000 board, 2005) by static recompilation. The player supplies a
MAME-format `ibara` ROM set; this repository holds no game data. Design: `docs/spec/design.md`. Verified facts about
the game, the board and MAME: `docs/notes/findings.md`. Work runs through foreman (`foreman.toml`).

## Rules

- **MAME's interpreter is the reference.** A change is right when the headless runner's trace equals the reference
  trace for the same scenario (`uv run ibara check`). Expected values come from MAME, never from a person or a model.
- **No agent-written unit tests.** A check is a case in `checks/*.toml`: a scenario, a frame range and what to
  compare. Do not write test code, assertions or expected hashes.
- **Never fit the check.** No special-casing of a scenario, a frame number or a hash; the runner never reads a
  reference trace. Code that reads `corpus/traces` outside `tools/ibtools` is a defect.
- **Timing is behaviour.** The CPU's cycle counts and the blitter's delays decide where slowdown happens. Do not drop
  or round them to make frames match.
- **No game data in git.** No ROM bytes, no dumps, no traces, no generated code (`build/` holds it). `uv run ibara
  nodata` checks.
- **Code taken from MAME keeps its header.** Only files under BSD-3-Clause may be adapted (`cv1k.cpp`, `cv1k_v.cpp`,
  `ymz770.cpp`, `rtc9701.cpp`, the SH core); keep the licence line and copyright holders, and say what the file was
  adapted from.
- **A guess is marked as one.** Hardware behaviour that is not taken from MAME's source or measured gets a comment
  starting `GUESS:` and a line in `docs/notes/findings.md`.
- **Locked, changed only by the owner:** `foreman.toml`, `tools/ibtools/**`, `checks/harness.toml`, `docs/foreman/**`,
  `docs/spec/**`, `docs/plans/**`, `CLAUDE.md`, `pyproject.toml`, `CMakeLists.txt`.

## Commands

- `uv run ibara check [--junit FILE] [checks/x.toml ...]`: build, run every case, compare with the reference.
- `uv run ibara reference scenarios/x.toml`: the reference trace's path (made on first use, about 0.6x real time).
- `uv run ibara snap scenarios/x.toml OUTDIR FRAME...`: PNGs of the reference at those frames.
- `uv run ibara cputrace scenarios/x.toml FIRST LAST local/cpu.txt`: every instruction the reference executes in
  those frames, with PC, R0-R15, PR, SR, GBR, VBR, MACH, MACL before it runs (about 90 MB and 35 s a frame, at most
  21 frames). Use it to find the first instruction where the runner and the reference part ways.
- `uv run ibara build`: MSVC + Ninja into `build/release`.

Background jobs use at most half the cores, at low priority. Never start MAME or the game with a window without
asking the owner first.
