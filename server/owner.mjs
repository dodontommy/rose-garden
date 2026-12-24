// The owner's hand on the board, over his own Cloudflare login:
//   node server/owner.mjs remove CODE     deletes a run
//   node server/owner.mjs block NAME      takes a name's runs off the lists and refuses new ones under it
//   node server/owner.mjs unblock NAME    lets the name share again (runs taken off stay off)
// With --local at the end: on wrangler's local copy of the database.
import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const args = process.argv.slice(2);
const local = args.at(-1) === "--local" && args.pop();
const [what, value = ""] = args;
const name = `'${value.toLowerCase().replaceAll("'", "''")}'`;
const best = (who) => `UPDATE runs SET best = (code = (SELECT code FROM runs r WHERE r.game = runs.game
  AND r.name_key = runs.name_key AND r.listed = 1 ORDER BY r.score DESC, r.created LIMIT 1)) WHERE listed = 1 AND name_key ${who};`;
let sql;
if (what === "remove" && /^[2-9A-HJKMNP-Z]{8}$/i.test(value)) {
  const code = `'${value.toUpperCase()}'`;
  // The name's next best takes the place first, while its name can still be read from the run.
  sql = `UPDATE runs SET listed = 0, best = 0 WHERE code = ${code};
${best(`= (SELECT name_key FROM runs WHERE code = ${code})`)}
DELETE FROM runs WHERE code = ${code};`;
} else if (what === "block" && /^[ -~]{1,12}$/.test(value)) {
  sql = `INSERT OR IGNORE INTO blocked VALUES (${name});
UPDATE runs SET listed = 0, best = 0 WHERE name_key = ${name};`;
} else if (what === "unblock" && /^[ -~]{1,12}$/.test(value)) {
  sql = `DELETE FROM blocked WHERE name_key = ${name};`;
} else {
  console.error("remove CODE | block NAME | unblock NAME");
  process.exit(2);
}
const dir = mkdtempSync(join(tmpdir(), "board-"));
const file = join(dir, "owner.sql"); // a file: no shell sees the name
writeFileSync(file, sql);
const r = spawnSync(`npx wrangler d1 execute rose-garden-board ${local ? "--local" : "--remote"} --yes --file "${file}"`,
  { cwd: import.meta.dirname, shell: true, stdio: "inherit" });
rmSync(dir, { recursive: true });
process.exit(r.status ?? 1);
