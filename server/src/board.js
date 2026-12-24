// The board of shared replays: a Cloudflare Worker over one D1 database (docs/spec/online-replays.md has the protocol).
// It checks sizes, shapes and rates, and never unpacks a replay: the checker plays each one elsewhere.
// Bindings: DB (D1), CHECK_SECRET (a secret).

const GAMES = ["ibara", "ibarablk", "pinkswts"];
const ALPHABET = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
const PACKED_MOST = 256 * 1024;
const BODY_MOST = Math.ceil(PACKED_MOST / 3) * 4 + 1024;
const PAGE = 20;
const PAGES_MOST = 500;
const HOUR_MOST = 10; // shares from one address in an hour
const DAY_BYTES_MOST = 20e6; // shared by everyone in a day
const DATABASE_MOST = 450e6; // the free plan's database ends at 500 MB
const TAKEN_MS = 30 * 60e3; // a run given to the checker is given again after this
const TRIES_MOST = 3;

const HEAD = "code, game, name, state, listed, score, stage, continues, frames, created";

class Refusal extends Error {
  constructor(status, word, more = {}) {
    super(word);
    this.status = status;
    this.body = { error: word, ...more };
  }
}

const json = (status, body) =>
  new Response(JSON.stringify(body), {
    status,
    headers: { "content-type": "application/json; charset=utf-8", "cache-control": "no-store",
               "x-content-type-options": "nosniff" },
  });
const nothing = () => new Response(null, { status: 204 });
const hex = (bytes) => [...new Uint8Array(bytes)].map((b) => b.toString(16).padStart(2, "0")).join("");
const random = (n) => crypto.getRandomValues(new Uint8Array(n));
const sha256 = async (text) => hex(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text)));
const day = (ms) => new Date(ms).toISOString().slice(0, 10);

function newCode() {
  let code = "";
  while (code.length < 8) {
    const b = random(1)[0];
    if (b < 248) code += ALPHABET[b % 31]; // 248 = 8 * 31: every letter as likely
  }
  return code;
}

async function readJson(request, most) {
  if (Number(request.headers.get("content-length") || 0) > most) throw new Refusal(413, "too_big");
  const parts = [];
  let size = 0;
  if (request.body)
    for (const reader = request.body.getReader(); ; ) {
      const { done, value } = await reader.read();
      if (done) break;
      size += value.length;
      if (size > most) {
        await reader.cancel();
        throw new Refusal(413, "too_big");
      }
      parts.push(value);
    }
  const all = new Uint8Array(size);
  let at = 0;
  for (const p of parts) {
    all.set(p, at);
    at += p.length;
  }
  try {
    const v = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(all));
    if (v && typeof v === "object" && !Array.isArray(v)) return v;
  } catch {}
  throw new Refusal(400, "bad_request");
}

// A row as the protocol says it.
function shown(row, whole) {
  const known = row.state === "checked";
  const run = {
    code: row.code, game: row.game, name: row.name, state: row.state, listed: row.listed === 1,
    score: known ? row.score : null, stage: known ? row.stage : null, continues: known ? row.continues : null,
    frames: known ? row.frames : null, shared: day(row.created),
  };
  if (whole) run.replay = row.replay;
  return run;
}

// Marks the name's best listed run of the game, after one came or went.
const markBest = (db, game, nameKey) =>
  db.prepare(`UPDATE runs SET best = (code = (SELECT code FROM runs WHERE game = ?1 AND name_key = ?2 AND listed = 1
              ORDER BY score DESC, created LIMIT 1)) WHERE game = ?1 AND name_key = ?2 AND listed = 1`)
    .bind(game, nameKey);

// Counts a share of `bytes` against its address and the day, or refuses it.
async function countShare(db, request, now, bytes) {
  const today = day(now);
  let salt = await db.prepare("SELECT salt FROM salts WHERE day = ?").bind(today).first();
  if (!salt) {
    await db.batch([
      db.prepare("DELETE FROM salts WHERE day <> ?").bind(today),
      db.prepare("DELETE FROM counts WHERE day <> ?").bind(today),
      db.prepare("INSERT OR IGNORE INTO salts VALUES (?, ?)").bind(today, hex(random(16))),
    ]);
    salt = await db.prepare("SELECT salt FROM salts WHERE day = ?").bind(today).first();
  }
  let address = request.headers.get("cf-connecting-ip") || "";
  if (address.includes(":")) address = address.split(":").slice(0, 4).join(":"); // IPv6: one home is a /64
  const who = `${new Date(now).getUTCHours()} ${await sha256(salt.salt + address)}`;
  const add = "INSERT INTO counts VALUES (?1, ?2, ?3) ON CONFLICT (key) DO UPDATE SET n = n + ?3 RETURNING n";
  const [mine, all] = await db.batch([
    db.prepare(add).bind(who, today, 1),
    db.prepare(add).bind("bytes", today, bytes),
  ]);
  if (mine.results[0].n > HOUR_MOST) throw new Refusal(429, "too_many");
  if (all.results[0].n > DAY_BYTES_MOST || (all.meta?.size_after ?? 0) > DATABASE_MOST) throw new Refusal(503, "closed");
}

async function share(request, db, now) {
  const b = await readJson(request, BODY_MOST);
  const text = (v, re) => typeof v === "string" && re.test(v);
  if (b.format !== 1 || !GAMES.includes(b.game) || !text(b.name, /^[!-~]([ -~]{0,10}[!-~])?$/) ||
      !text(b.version, /^[0-9A-Za-z.-]{1,20}$/) || !text(b.replay, /^[A-Za-z0-9+/]+={0,2}$/) ||
      b.replay.length % 4 !== 0)
    throw new Refusal(400, "bad_request");
  if (b.replay.length > Math.ceil(PACKED_MOST / 3) * 4) throw new Refusal(413, "too_big");
  // A zlib stream's first two bytes.
  const [cmf, flg] = [...atob(b.replay.slice(0, 4))].map((c) => c.charCodeAt(0));
  if ((cmf & 15) !== 8 || (cmf * 256 + flg) % 31 !== 0) throw new Refusal(400, "bad_request");

  const nameKey = b.name.toLowerCase();
  if (await db.prepare("SELECT 1 FROM blocked WHERE name_key = ?").bind(nameKey).first())
    throw new Refusal(403, "name_blocked");
  const hash = await sha256(b.replay);
  const known = () => db.prepare("SELECT code FROM runs WHERE replay_hash = ?").bind(hash).first();
  const before = await known();
  if (before) throw new Refusal(409, "already_shared", { code: before.code });
  await countShare(db, request, now, b.replay.length);

  const deleteKey = hex(random(16));
  const deleteHash = await sha256(deleteKey);
  for (let i = 0; i < 3; ++i) {
    const code = newCode();
    const done = await db.prepare(`INSERT OR IGNORE INTO runs
      (code, game, name, name_key, version, replay, replay_hash, delete_hash, created) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`)
      .bind(code, b.game, b.name, nameKey, b.version, b.replay, hash, deleteHash, now).run();
    if (done.meta.changes) return json(201, { code, delete_key: deleteKey });
    const other = await known(); // the same run sent twice at once
    if (other) throw new Refusal(409, "already_shared", { code: other.code });
  }
  throw new Error("no free code");
}

async function open(code, db) {
  const row = await db.prepare(`SELECT ${HEAD}, replay FROM runs WHERE code = ?`).bind(code).first();
  if (!row) throw new Refusal(404, "not_found");
  return json(200, shown(row, true));
}

async function remove(request, code, db) {
  const row = await db.prepare("SELECT game, name_key, delete_hash FROM runs WHERE code = ?").bind(code).first();
  if (!row) throw new Refusal(404, "not_found");
  if ((await sha256(request.headers.get("x-delete-key") || "")) !== row.delete_hash) throw new Refusal(403, "wrong_key");
  await db.batch([db.prepare("DELETE FROM runs WHERE code = ?").bind(code), markBest(db, row.game, row.name_key)]);
  return nothing();
}

async function list(game, kind, url, db) {
  const text = url.searchParams.get("page") ?? "0";
  const page = /^\d{1,3}$/.test(text) ? Number(text) : PAGES_MOST;
  if (!GAMES.includes(game) || page >= PAGES_MOST) throw new Refusal(400, "bad_request");
  const which = kind === "top" ? "best = 1 ORDER BY score DESC, created" : "listed = 1 ORDER BY created DESC";
  const { results } = await db.prepare(`SELECT ${HEAD} FROM runs WHERE game = ? AND ${which} LIMIT ? OFFSET ?`)
    .bind(game, PAGE + 1, page * PAGE).all();
  return json(200, { runs: results.slice(0, PAGE).map((r) => shown(r, false)), more: results.length > PAGE });
}

async function isChecker(request, secret) {
  const said = request.headers.get("authorization") || "";
  return !!secret && (await sha256(said)) === (await sha256(`Bearer ${secret}`));
}

async function nextToCheck(db, now) {
  await db.prepare("UPDATE runs SET state = 'failed' WHERE state = 'waiting' AND tries >= ? AND taken < ?")
    .bind(TRIES_MOST, now - TAKEN_MS).run();
  const row = await db.prepare(`UPDATE runs SET taken = ?1, tries = tries + 1 WHERE code =
    (SELECT code FROM runs WHERE state = 'waiting' AND taken < ?2 ORDER BY created LIMIT 1) RETURNING ${HEAD}, replay`)
    .bind(now, now - TAKEN_MS).first();
  return row ? json(200, shown(row, true)) : nothing();
}

async function checked(request, code, db) {
  const b = await readJson(request, 4096);
  const row = await db.prepare("SELECT game, name_key, created, state FROM runs WHERE code = ?").bind(code).first();
  if (!row) throw new Refusal(404, "not_found");
  if (b.result === "not_a_replay") {
    await db.batch([db.prepare("DELETE FROM runs WHERE code = ?").bind(code), markBest(db, row.game, row.name_key)]);
    return nothing();
  }
  if (b.result === "differs") {
    await db.batch([db.prepare("UPDATE runs SET state = 'failed', listed = 0, best = 0 WHERE code = ?").bind(code),
                    markBest(db, row.game, row.name_key)]);
    return nothing();
  }
  // A run that ended before a score was shown says -1: it opens by its code, and is on no list.
  const count = (v) => Number.isSafeInteger(v) && v >= 0;
  if (b.result !== "ok" || !(count(b.score) || b.score === -1) || !count(b.continues) || !count(b.frames) || typeof b.ranked !== "boolean" ||
      !count(b.stage) || b.stage > 99 || !/^[0-9a-f]{64}$/.test(b.fingerprint))
    throw new Refusal(400, "bad_request");
  // The same run sent again with other spelling: the first one stands.
  const earlier = await db.prepare("SELECT 1 FROM runs WHERE fingerprint = ? AND code <> ? AND created <= ? LIMIT 1")
    .bind(b.fingerprint, code, row.created).first();
  await db.batch([
    db.prepare(`UPDATE runs SET state = 'checked', listed = ?, best = 0, score = ?, stage = ?, continues = ?, frames = ?,
                fingerprint = ? WHERE code = ?`)
      .bind(b.ranked && b.score > 0 && !earlier ? 1 : 0, b.score < 0 ? null : b.score, b.stage, b.continues, b.frames, b.fingerprint, code),
    markBest(db, row.game, row.name_key),
  ]);
  return nothing();
}

async function answer(request, env) {
  const url = new URL(request.url);
  const now = Date.now();
  const [, v1, what, a, b, rest] = url.pathname.split("/");
  const is = (method, ...path) => request.method === method && path.every(Boolean) && rest === undefined;
  if (v1 !== "v1") throw new Refusal(404, "not_found");
  if (what === "runs") {
    if (a === undefined && is("POST")) return share(request, env.DB, now);
    if (b === undefined && is("GET", a)) return open(a, env.DB);
    if (b === undefined && is("DELETE", a)) return remove(request, a, env.DB);
  }
  if (what === "games" && (b === "top" || b === "new") && is("GET", a)) return list(a, b, url, env.DB);
  if (what === "check" && b === undefined && is("POST", a)) {
    if (!(await isChecker(request, env.CHECK_SECRET))) throw new Refusal(403, "wrong_key");
    return a === "next" ? nextToCheck(env.DB, now) : checked(request, a, env.DB);
  }
  throw new Refusal(404, "not_found");
}

export default {
  async fetch(request, env) {
    try {
      return await answer(request, env);
    } catch (e) {
      if (e instanceof Refusal) return json(e.status, e.body);
      console.error(e.stack || String(e));
      return json(503, { error: "closed" });
    }
  },
};
