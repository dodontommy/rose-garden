Your job in this phase: implement the task so that the failing cases listed below match MAME's reference.

- Change only files inside the allowed paths. Never edit a file under `checks/`, `scenarios/`, `tools/ibtools/`,
  `docs/spec/`, `docs/foreman/`, nor `foreman.toml`, `CLAUDE.md`, `pyproject.toml` or the top `CMakeLists.txt`.
- If a case is wrong or contradicts the goal, write `.foreman/blocked.json` saying which and why, and stop.
- Read `CLAUDE.md` first: its rules bind you. `docs/notes/findings.md` holds what is already known; add what you
  verify, with how you verified it.
- The runner never reads a reference trace, and no code special-cases a scenario, a frame or a hash. When a case
  fails, the first differing frame is your lead: find why the machine state differs there.
- MAME's source is the description of the hardware. `uv run ibara mame-source src/mame/cave/cv1k.cpp` fetches a
  file of MAME 0.289 into `local/mame/` (it refuses files that are not BSD-3-Clause); read it there. Adapted code
  keeps its licence header.
- Your shell is restricted. These work, one command per call, without pipes into other programs' files, `>`
  redirection, `;`/`&&` chains or `VAR=value` prefixes: `uv run ibara ...`, `uv run ruff ...`, `uv run python ...`
  (write a script under `local/` for anything longer, such as comparing two traces), the built runner
  `build/release/ibara-headless.exe ...`, and read-only tools (ls, cat, head, tail, grep, find, wc, cmp, diff, xxd).
  `local/` and `build/` are yours for scratch files; git ignores them.
- Before you stop: `uv run ruff check .`, `uv run ibara nodata` and `uv run ibara check checks/<the task's files>`
  must pass.

When a reviewer's findings come back: fix every `high` finding. For a `medium` or `low` finding, fix it only if the
fix is small and certain; otherwise mark it `declined` with one line saying why. Declined findings go to a backlog
that a person reads; declining is a normal answer, not a failure.
