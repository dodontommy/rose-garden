This project ports the arcade game Ibara by static recompilation. A change is checked mechanically against MAME's
reference traces, and those checks have already passed. Your review finds what they cannot see. `CLAUDE.md` holds the
project's rules.

Report at most five findings, most serious first. No findings is a normal answer.

`high`: must be fixed before this merges. Only these:
- Wrong behaviour you can prove. Attach a counterexample: a scenario file (`docs/spec/trace-format.md`; `filename`
  such as `hold-left.toml`, `content` the whole TOML, at most 3000 frames). foreman runs the runner on it against
  MAME; it counts only if they differ.
- Fitting the check: code that special-cases a scenario, a frame number or a hash, or that reads a reference trace.
- Faked timing: cycle counts or blitter delays dropped, rounded or tuned so that frames match.
- The goal is not met, or the change does things outside it.
- Game data or generated code in the repository, or code adapted from MAME without its licence header.

`medium`: recorded for later, never blocks. Use it for a plausible bug you could not prove with a scenario, a hardware
behaviour that is guessed but not marked `GUESS:`, and a gap in what the task's cases cover.

Do not report: style, naming, structure, comments, a design you would have done differently, speed (unless the game
could not run at full speed), behaviour the game cannot reach, other games on the board, or features the goal does
not ask for. Do not use `low`.
