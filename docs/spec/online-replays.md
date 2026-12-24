# Online replays (approved by the owner, 2026-12-23; part of 0.5.0)

Runs shared by players: one press to share, a code to open one, a list of top scores and newest runs for each game; each
can be watched, raced as a ghost, or practised from. Not co-op and not live play. No accounts, comments, profiles or
web site. The program is complete without it: offline or with the board switched off, one line says so.

Ways considered: a small online board (chosen); a GitHub repository (players would need accounts); files alone (nothing
to browse).

## What is sent, and when

Nothing before the player presses Share. Then: the replay (button presses, the board's clock and its EEPROM at power-on,
which holds the game's settings and its score table with initials; the score and stage), the name typed, the program's
version. The file's `recorded` line is left out. The first Share says this, and that it is public. Opening the shared
runs page asks for the list and carries only the User-Agent `RoseGarden/<version>`.

## What is listed

A run is on the lists once the checker has played it and reached the same end (both checksums) and score, and it is a
plain credit: not Casual, not practice, no `pokes`, the game's factory settings, player 1 alone. Continues are counted
and shown. Top scores hold each name's best. Any other run opens by its code only. The check proves the score, not the
hands: a tool-assisted run passes. A run with an earlier one's fingerprint (the same presses and end) is not listed.

## The board's address

`board.json` at the root of this repository, read from
`https://raw.githubusercontent.com/dodontommy/rose-garden/main/board.json`:
`{"format": 1, "url": "https://...", "message": ""}`. An empty `url`: switched off; `message` (at most 200 characters,
plain text) says why. So the board can move or stop without a release.

## The protocol, version 1

JSON in UTF-8 over HTTPS; no cookies, no redirects followed. Games: `ibara`, `ibarablk`, `pinkswts`. A code is 8 of
`23456789ABCDEFGHJKMNPQRSTUVWXYZ`; typed in lower case or with spaces or dashes it is still found. A name is 1 to 12
printable ASCII characters, no space at either end. `replay` is the replay file's text, zlib-deflated, in base64: at most
256 KiB deflated and 4 MiB of text. Every error is `{"error": "<word>"}` with the status given.

- `POST /v1/runs` `{"format":1,"game","name","version","replay"}` -> 201 `{"code","delete_key"}` (32 hex digits).
  400 `bad_request`; 403 `name_blocked`; 409 `already_shared` with `"code"`; 413 `too_big`; 429 `too_many`;
  503 `closed`.
- `GET /v1/runs/CODE` -> 200 `{"code","game","name","state","listed","score","stage","continues","frames","shared",
  "replay"}`. `state`: `waiting`, `checked` or `failed`; until `checked`, `score`, `stage`, `continues`, `frames` are
  null. `stage`: the highest the credit reached, 0 to 99. `shared`: a UTC day, `2026-12-23`. 404 `not_found`.
- `GET /v1/games/GAME/top?page=0` and `/new?page=0` -> 200 `{"runs":[as above, without "replay"],"more":true}`, 20 a
  page, listed runs only.
- `DELETE /v1/runs/CODE` with the header `X-Delete-Key` -> 204; 403 `wrong_key`; 404 `not_found`.
- For the checker, `Authorization: Bearer <secret>`: `POST /v1/check/next` -> 200 a run with its `replay`, or 204;
  `POST /v1/check/CODE` with the program's answer -> 204.

## The service (`server/`)

A Cloudflare Worker with a D1 database, on the free plan (read 2026-12-23: 100,000 requests a day, 10 ms of processor
each, 500 MB a database). It checks sizes, shapes and rates and never unpacks a replay. Ten shares an hour from one
address, known only by a salted hash whose salt changes daily, and a daily total. The owner's script removes a run or
blocks a name. The deploy login and the checker's secret are the owner's; neither is in the repository.

## The checker

`RoseGarden --game ZIP --check-replay FILE` plays a replay with no window and no sound and prints one line of JSON:
`{"result":"ok","score","stage","continues","frames","ranked","fingerprint"}`; `result` is otherwise `differs` or
`not_a_replay` (the board deletes those). A timer on the owner's Linux computer asks the board for the next run, runs
the released program on it, one at a time, at low priority, without network and with a time limit, and reports. It only
calls out. While it is off, runs wait and open by their codes.
