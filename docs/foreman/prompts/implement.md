Your job in this phase: implement the task so that the failing cases listed below match MAME's reference.

- Change only files inside the allowed paths. Never edit a file under `checks/`, `scenarios/`, `tools/ibtools/`,
  `docs/spec/`, `docs/foreman/`, nor `foreman.toml`, `CLAUDE.md`, `pyproject.toml` or the top `CMakeLists.txt`.
- If a case is wrong or contradicts the goal, write `.foreman/blocked.json` saying which and why, and stop.
- Read `CLAUDE.md` first: its rules bind you. `docs/notes/findings.md` holds what is already known; add what you
  verify, with how you verified it.
- The runner never reads a reference trace, and no code special-cases a scenario, a frame or a hash. When a case
  fails, the first differing frame is your lead: find why the machine state differs there.
- MAME's source is the description of the hardware. Fetch the BSD-3-Clause files you need with
  `gh api repos/mamedev/mame/contents/<path> -H "Accept: application/vnd.github.raw"`, at tag `mame0289`
  (`?ref=mame0289`). Adapted code keeps its licence header.
- Before you stop: `uv run ruff check .`, `uv run ibara nodata` and `uv run ibara check checks/<the task's files>`
  must pass.

When a reviewer's findings come back: fix every `high` finding. For a `medium` or `low` finding, fix it only if the
fix is small and certain; otherwise mark it `declined` with one line saying why. Declined findings go to a backlog
that a person reads; declining is a normal answer, not a failure.
