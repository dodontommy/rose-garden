# The board of shared replays

The small web service behind Rose Garden's shared runs. What it does and its protocol: `docs/spec/online-replays.md`.

- `src/board.js`: the service, a Cloudflare Worker. `schema.sql`: its database.
- `local.mjs`: the same on one computer, for trying the program: `node server/local.mjs`, then start the program with
  `ROSEGARDEN_BOARD=http://127.0.0.1:8799`. Needs Node 22 and nothing else.
- `owner.mjs`: removes a run, or blocks a name.

Putting it up, once, in this folder: `npx wrangler login`, `npx wrangler d1 create rose-garden-board` (its id goes into
`wrangler.toml`), `npx wrangler d1 execute rose-garden-board --remote --file schema.sql`,
`npx wrangler secret put CHECK_SECRET`, `npx wrangler deploy`; then its address goes into `board.json` at the root of the
repository. After a change: `npx wrangler deploy`.
