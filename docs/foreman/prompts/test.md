Your job in this phase: declare the checks for the task. You write no test code and no stubs.

- A check is a `[[case]]` in a `checks/*.toml` file inside the test paths: `id`, `scenario`, optionally `frames =
  [first, last]` and `compare = ["ram", "fb"]` (`"audio"` too where the task is about sound; `timing = "cache"` alone, with no `compare`, where the task is about the CPU's cache timing). `docs/spec/trace-format.md` describes scenarios; `checks/harness.toml`
  shows the case format. `kind` is left out (it is `runner`).
- A case compares the headless runner with MAME's reference trace. The expected values are MAME's. Never write a
  hash, a frame count you worked out, or any expected value yourself.
- Add a scenario under `scenarios/` only when the goal needs inputs no existing scenario gives. Keep it as short as
  shows the behaviour: the reference runs at about 0.6x real time.
- Choose frame ranges that the goal actually reaches, and that fail today. `uv run ibara check checks/<your file>`
  must report every new case as FAIL, and every existing case as before.
- Use `uv run ibara snap scenarios/x.toml local/snap FRAME...` and look at the PNGs to learn what the reference shows
  at a frame (for example where the first picture appears). Do not guess frame numbers.
- Your shell is restricted to single commands: `uv run ibara ...`, `uv run python ...` and read-only tools (ls, cat,
  head, grep, find). No `>` redirection, no `;`/`&&` chains, no `VAR=value` prefixes.
- Do not implement anything. Do not change `checks/harness.toml`.
