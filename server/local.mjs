// The board on this computer alone, for trying the program against it: `node server/local.mjs [PORT] [FILE.db]`, then
// start the program with ROSEGARDEN_BOARD=http://127.0.0.1:PORT. The Worker itself, over Node's own SQLite.
import { createServer } from "node:http";
import { readFileSync } from "node:fs";
import { DatabaseSync } from "node:sqlite";
import board from "./src/board.js";

const port = Number(process.argv[2] || 8799);
const sqlite = new DatabaseSync(process.argv[3] || ":memory:");
sqlite.exec(readFileSync(new URL("schema.sql", import.meta.url), "utf8"));

// D1's few calls the Worker uses.
const statement = (sql, values = []) => ({
  bind: (...v) => statement(sql, v),
  all: async () => ({ results: sqlite.prepare(sql).all(...values), meta: {} }),
  first: async () => sqlite.prepare(sql).get(...values) ?? null,
  run: async () => ({ meta: { changes: Number(sqlite.prepare(sql).run(...values).changes) } }),
});
const DB = {
  prepare: (sql) => statement(sql),
  batch: async (all) => {
    sqlite.exec("BEGIN");
    try {
      const out = [];
      for (const s of all) out.push(await s.all());
      sqlite.exec("COMMIT");
      return out;
    } catch (e) {
      sqlite.exec("ROLLBACK");
      throw e;
    }
  },
};

createServer(async (req, res) => {
  const chunks = [];
  for await (const c of req) chunks.push(c);
  const has = !["GET", "HEAD"].includes(req.method) && chunks.length > 0;
  const r = await board.fetch(
    new Request(`http://127.0.0.1:${port}${req.url}`,
      { method: req.method, headers: { "cf-connecting-ip": "127.0.0.1", ...req.headers }, body: has ? Buffer.concat(chunks) : undefined }),
    { DB, CHECK_SECRET: process.env.CHECK_SECRET || "local" });
  res.writeHead(r.status, Object.fromEntries(r.headers));
  res.end(Buffer.from(await r.arrayBuffer()));
}).listen(port, "127.0.0.1", () => console.log(`the board: http://127.0.0.1:${port}`));
