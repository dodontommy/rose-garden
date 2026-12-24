-- The board's database (docs/spec/online-replays.md). Safe to run again.
CREATE TABLE IF NOT EXISTS runs (
  code TEXT PRIMARY KEY,
  game TEXT NOT NULL,
  name TEXT NOT NULL,
  name_key TEXT NOT NULL,          -- the name in lower case: one player's runs, and what a block goes by
  version TEXT NOT NULL,
  replay TEXT NOT NULL,            -- base64 of the deflated file, as it came
  replay_hash TEXT NOT NULL UNIQUE,
  delete_hash TEXT NOT NULL,
  created INTEGER NOT NULL,        -- ms
  state TEXT NOT NULL DEFAULT 'waiting',
  taken INTEGER NOT NULL DEFAULT 0, tries INTEGER NOT NULL DEFAULT 0,  -- the checker's turns at it
  listed INTEGER NOT NULL DEFAULT 0,
  best INTEGER NOT NULL DEFAULT 0, -- this name's best listed run of the game
  score INTEGER, stage INTEGER, continues INTEGER, frames INTEGER, fingerprint TEXT
);
CREATE INDEX IF NOT EXISTS runs_top ON runs (game, best, score DESC, created);
CREATE INDEX IF NOT EXISTS runs_new ON runs (game, listed, created DESC);
CREATE INDEX IF NOT EXISTS runs_name ON runs (game, name_key, listed, score DESC, created);
CREATE INDEX IF NOT EXISTS runs_waiting ON runs (state, created);
CREATE INDEX IF NOT EXISTS runs_fingerprint ON runs (fingerprint);
CREATE TABLE IF NOT EXISTS blocked (name_key TEXT PRIMARY KEY);
-- How much was shared: per hour and hashed address, and per day. Both, and the day's salt, go when the day is over.
CREATE TABLE IF NOT EXISTS counts (key TEXT PRIMARY KEY, day TEXT NOT NULL, n INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS salts (day TEXT PRIMARY KEY, salt TEXT NOT NULL);
