Your job in this phase: implement the task on the program the player runs, `RoseGarden.exe` (`app/`).

- Read `CLAUDE.md` and `docs/spec/app.md` first: they bind you. The spec's "Menus" section describes the look; it
  is a requirement, not decoration to skip.
- Change only files inside the allowed paths. Never edit a file under `checks/`, `scenarios/`, `tools/ibtools/`,
  `docs/spec/`, `docs/foreman/`, nor `foreman.toml`, `CLAUDE.md`, `pyproject.toml` or the top `CMakeLists.txt`.
- The machine's behaviour must not change: `uv run ibara check` keeps passing. Share the machine's code with the
  headless runner; do not copy it.
- **Never run `RoseGarden.exe` itself**, and never run the program without `--selftest`: a person is using this
  PC, a window or sound would interrupt them, and their launcher refuses to start their own game while a process
  named `RoseGarden.exe` is running. The build leaves a copy, `build/release/RoseGardenCheck.exe`; run that one.
  `uv run ibara smoke` builds the program and runs the self-test hidden; the pictures land in `local/selftest/`. Read those PNGs yourself after every change to a screen: they are what the player will see, and
  you are the first person to look. Fix what looks wrong, cramped, misaligned, unreadable or dull.
- Add a self-test step for each thing the task makes the program do, and its name to `app/selftest-steps.txt`. A
  step checks something real; a step that always reports `ok` is a defect.
- No agent-written unit tests. No game data or game art in the repository; nothing under GPL or LGPL.
- Your shell is restricted. These work, one command per call, without `>` redirection, `;`/`&&` chains or
  `VAR=value` prefixes: `uv run ibara ...`, `uv run ruff ...`, `uv run python ...` (write a script under `local/`
  for anything longer), `build/release/ibara-headless.exe ...`,
  `build/release/RoseGardenCheck.exe --selftest OUT ...` (`--selftest` first), and read-only tools (ls, cat, head, tail, grep, find, wc, cmp, diff, xxd). `local/` and
  `build/` are yours for scratch files.
- If the task cannot be done as written, write `.foreman/blocked.json` saying why, and stop.
- Before you stop: `uv run ruff check .`, `uv run ibara nodata`, `uv run ibara check` and `uv run ibara smoke` pass.

When a reviewer's findings come back: fix every `high` finding. For a `medium` or `low` finding, fix it only if the
fix is small and certain; otherwise mark it `declined` with one line saying why.
